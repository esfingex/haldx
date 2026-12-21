// SPDX-License-Identifier: MIT
//! Deterministic, verification-gated fixes for `haldx-forge` findings.
//!
//! The rule catalog only contains Win32 HLE translations whose behavior is
//! side-effect free or locally owned (string comparison, disk-space queries,
//! resource lookup, process-heap blocks). Rules emit a self-contained C++
//! include with runtime self-tests; unresolved findings stay explicitly in the
//! review plan instead of being turned into permissive stubs. The generic
//! mechanism lives here; each cartridge owns its runtime tree and QA gates.

use std::collections::HashSet;
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader};
use std::path::{Path, PathBuf};

use crate::forge::escape_json;
use crate::forge_audit::{collect_findings, read_imports};

pub const GENERATED_FILE: &str = "runtime/guest_hle_generated.inc";

#[derive(Debug, Clone, Default)]
pub struct FixSummary {
    pub generated_rules: usize,
    pub applied: bool,
    pub missing_imports_before: usize,
    pub missing_imports_after: usize,
    pub missing_overrides: usize,
    pub unsupported_families: usize,
    pub suspicious_boundaries: usize,
    pub output: PathBuf,
}

#[derive(Debug, Clone, Copy)]
struct SafeRule {
    dll: &'static str,
    export: &'static str,
    implementation: &'static str,
    test: &'static str,
}

const LSTRCMPIA_IMPL: &str = r#"
inline void forge_lstrcmpiA_impl() {
    const std::string left = arg(0) ? guestString(arg(0)) : std::string{};
    const std::string right = arg(1) ? guestString(arg(1)) : std::string{};
    const int comparison = strcasecmp(left.c_str(), right.c_str());
    ret(comparison < 0 ? UINT32_MAX : comparison > 0 ? 1u : 0u, 2);
}
"#;

const LSTRCMPIA_TEST: &str = r#"    {
        const uint32_t test_fn = forge_test_import("kernel32.dll!lstrcmpiA");
        const uint32_t test_data = allocate(32);
        std::memset(ptr(test_data, 32), 0, 32);
        std::memcpy(ptr(test_data, 8), "AbC", 4);
        std::memcpy(ptr(test_data + 8, 8), "aBc", 4);
        bool test_ok = callGuest(test_fn, {test_data, test_data + 8}) == 0;
        std::memcpy(ptr(test_data + 8, 8), "abd", 4);
        test_ok = test_ok && callGuest(test_fn, {test_data, test_data + 8}) == UINT32_MAX;
        std::memcpy(ptr(test_data + 8, 8), "abb", 4);
        test_ok = test_ok && callGuest(test_fn, {test_data, test_data + 8}) == 1;
        heaps->free(GuestHeaps::process, test_data);
        if (!test_ok)
            throw GuestStop("generated HLE lstrcmpiA self-test failed");
    }
"#;

const DISK_FREE_A_IMPL: &str = r#"
inline uint32_t forge_put_dword(uint32_t address, uint32_t value) {
    if (!address)
        return 1;
    if (!memory || !memory->writable(address, 4))
        return 0;
    write32(address, value);
    return 1;
}

inline void forge_GetDiskFreeSpaceA_impl() {
    if (!forge_put_dword(arg(1), 8) || !forge_put_dword(arg(2), 512) ||
        !forge_put_dword(arg(4), 4194304u) || !forge_put_dword(arg(3), 3145728u)) {
        lastError = 87;
        ret(0, 5);
        return;
    }
    ret(1, 5);
}
"#;

const DISK_FREE_A_TEST: &str = r#"    {
        const uint32_t test_fn = forge_test_import("kernel32.dll!GetDiskFreeSpaceA");
        const uint32_t test_root = ansiString("C:\\");
        const uint32_t test_data = allocate(32);
        std::memset(ptr(test_data, 32), 0x5a, 32);
        const uint32_t test_result = callGuest(
            test_fn, {test_root, test_data, test_data + 4, test_data + 8, test_data + 12});
        const bool test_ok = test_result == 1 && read32(test_data) == 8 &&
                             read32(test_data + 4) == 512 && read32(test_data + 8) == 3145728u &&
                             read32(test_data + 12) == 4194304u &&
                             read32(test_data + 16) == 0x5a5a5a5au;
        heaps->free(GuestHeaps::process, test_root);
        heaps->free(GuestHeaps::process, test_data);
        if (!test_ok)
            throw GuestStop("generated HLE GetDiskFreeSpaceA self-test failed");
    }
"#;

const DISK_FREE_EX_A_IMPL: &str = r#"
inline uint32_t forge_put_qword(uint32_t address, uint64_t value) {
    if (!address)
        return 1;
    if (!memory || !memory->writable(address, 8))
        return 0;
    write32(address, static_cast<uint32_t>(value));
    write32(address + 4, static_cast<uint32_t>(value >> 32));
    return 1;
}

inline void forge_GetDiskFreeSpaceExA_impl() {
    constexpr uint64_t free_bytes = 12ull * 1024ull * 1024ull * 1024ull;
    constexpr uint64_t total_bytes = 16ull * 1024ull * 1024ull * 1024ull;
    if (!forge_put_qword(arg(1), free_bytes) || !forge_put_qword(arg(2), total_bytes) ||
        !forge_put_qword(arg(3), free_bytes)) {
        lastError = 87;
        ret(0, 4);
        return;
    }
    ret(1, 4);
}
"#;

const DISK_FREE_EX_A_TEST: &str = r#"    {
        const uint32_t test_fn = forge_test_import("kernel32.dll!GetDiskFreeSpaceExA");
        const uint32_t test_root = ansiString("C:\\");
        const uint32_t test_data = allocate(48);
        std::memset(ptr(test_data, 48), 0x5a, 48);
        const uint32_t test_result =
            callGuest(test_fn, {test_root, test_data, test_data + 8, test_data + 16});
        const bool test_ok = test_result == 1 && read32(test_data) == 0 &&
                             read32(test_data + 4) == 3 && read32(test_data + 8) == 0 &&
                             read32(test_data + 12) == 4 && read32(test_data + 16) == 0 &&
                             read32(test_data + 20) == 3 && read32(test_data + 24) == 0x5a5a5a5au;
        heaps->free(GuestHeaps::process, test_root);
        heaps->free(GuestHeaps::process, test_data);
        if (!test_ok)
            throw GuestStop("generated HLE GetDiskFreeSpaceExA self-test failed");
    }
"#;

const GLOBAL_ALLOC_IMPL: &str = r#"
inline void forge_GlobalAlloc_impl() {
    const uint32_t flags = arg(0);
    const uint32_t bytes = arg(1);
    (void)flags; // Fixed/moveable HGLOBALs are represented by a usable block address.
    const uint32_t block = heaps->alloc(GuestHeaps::process, 0, bytes);
    if (!block) {
        lastError = 8;
        ret(0, 2);
        return;
    }
    ret(block, 2);
}
"#;

const GLOBAL_FREE_IMPL: &str = r#"
inline void forge_GlobalFree_impl() {
    const uint32_t block = arg(0);
    if (!block) {
        ret(0, 1);
        return;
    }
    if (!heaps->free(GuestHeaps::process, block)) {
        lastError = 6;
        ret(block, 1);
        return;
    }
    ret(0, 1);
}
"#;

const GLOBAL_ALLOC_TEST: &str = r#"    {
        const uint32_t test_alloc = forge_test_import("kernel32.dll!GlobalAlloc");
        const uint32_t test_block = callGuest(test_alloc, {0x40u, 48u});
        bool test_ok = test_block != 0 && memory->writable(test_block, 48);
        if (test_ok) {
            for (uint32_t i = 0; i < 48; ++i)
                if (static_cast<const unsigned char*>(ptr(test_block + i, 1))[0] != 0)
                    test_ok = false;
            write32(test_block, 0x12345678u);
            test_ok = test_ok && read32(test_block) == 0x12345678u;
        }
        if (test_block)
            heaps->free(GuestHeaps::process, test_block);
        if (!test_ok)
            throw GuestStop("generated HLE GlobalAlloc self-test failed");
    }
"#;

const GLOBAL_FREE_TEST: &str = r#"    {
        const uint32_t test_free = forge_test_import("kernel32.dll!GlobalFree");
        const uint32_t test_block = heaps->alloc(GuestHeaps::process, 8, 48);
        bool test_ok = test_block != 0 && callGuest(test_free, {test_block}) == 0 &&
                       heaps->size(GuestHeaps::process, test_block) == UINT32_MAX;
        test_ok = test_ok && callGuest(test_free, {0}) == 0 &&
                  heaps->free(GuestHeaps::process, 0x1234u) == false;
        if (!test_ok)
            throw GuestStop("generated HLE GlobalFree self-test failed");
    }
"#;

const FIND_RESOURCE_W_IMPL: &str = r#"
inline uint32_t forge_resource_arg_w(uint32_t value, bool& allocated) {
    allocated = false;
    if (value <= 0xffffu)
        return value;
    const std::vector<uint16_t> wide = wideString(value);
    std::string text;
    text.reserve(wide.size());
    for (uint16_t code : wide) {
        const int byte = encodeByte(1252, code);
        text.push_back(byte < 0 ? '?' : static_cast<char>(byte));
    }
    allocated = true;
    return ansiString(text);
}

inline void forge_FindResourceW_impl() {
    bool name_allocated = false;
    bool type_allocated = false;
    const uint32_t name = forge_resource_arg_w(arg(1), name_allocated);
    const uint32_t type = forge_resource_arg_w(arg(2), type_allocated);
    const uint32_t result = locateResource(arg(0), name, type, 0x409u);
    if (name_allocated)
        heaps->free(GuestHeaps::process, name);
    if (type_allocated)
        heaps->free(GuestHeaps::process, type);
    ret(result, 3);
}
"#;

const FIND_RESOURCE_W_TEST: &str = r#"    {
        const uint32_t test_fn = forge_test_import("kernel32.dll!FindResourceW");
        bool test_ok = callGuest(test_fn, {0, 1, 3}) == locateResource(0, 1, 3, 0x409);
        const std::string test_missing = "__forge_missing_resource__";
        std::vector<uint16_t> test_wide(test_missing.begin(), test_missing.end());
        test_wide.push_back(0);
        const uint32_t test_name = allocate(static_cast<uint32_t>(test_wide.size() * 2));
        std::memcpy(ptr(test_name, test_wide.size() * 2), test_wide.data(), test_wide.size() * 2);
        test_ok = test_ok && callGuest(test_fn, {0, test_name, 3}) == 0;
        heaps->free(GuestHeaps::process, test_name);
        if (!test_ok)
            throw GuestStop("generated HLE FindResourceW self-test failed");
    }
"#;

const SAFE_RULES: &[SafeRule] = &[
    SafeRule {
        dll: "kernel32.dll",
        export: "lstrcmpiA",
        implementation: LSTRCMPIA_IMPL,
        test: LSTRCMPIA_TEST,
    },
    SafeRule {
        dll: "kernel32.dll",
        export: "GetDiskFreeSpaceA",
        implementation: DISK_FREE_A_IMPL,
        test: DISK_FREE_A_TEST,
    },
    SafeRule {
        dll: "kernel32.dll",
        export: "GetDiskFreeSpaceExA",
        implementation: DISK_FREE_EX_A_IMPL,
        test: DISK_FREE_EX_A_TEST,
    },
    SafeRule {
        dll: "kernel32.dll",
        export: "GlobalAlloc",
        implementation: GLOBAL_ALLOC_IMPL,
        test: GLOBAL_ALLOC_TEST,
    },
    SafeRule {
        dll: "kernel32.dll",
        export: "GlobalFree",
        implementation: GLOBAL_FREE_IMPL,
        test: GLOBAL_FREE_TEST,
    },
    SafeRule {
        dll: "kernel32.dll",
        export: "FindResourceW",
        implementation: FIND_RESOURCE_W_IMPL,
        test: FIND_RESOURCE_W_TEST,
    },
];

fn existing_rule_names(path: &Path) -> io::Result<HashSet<String>> {
    let mut names = HashSet::new();
    let file = match File::open(path) {
        Ok(file) => file,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(names),
        Err(error) => return Err(error),
    };
    for line in BufReader::new(file).lines() {
        let line = line?;
        if let Some(name) = line.strip_prefix("// forge-rule: ") {
            names.insert(name.trim().to_string());
        }
    }
    Ok(names)
}

fn render_generated_source(rules: &[SafeRule]) -> String {
    let mut out = String::new();
    out.push_str("// SPDX-License-Identifier: MIT\n");
    out.push_str("// Generated by `haldx-forge fix`. Re-run instead of editing by hand.\n");
    for rule in rules {
        out.push_str(&format!("// forge-rule: {}!{}\n", rule.dll, rule.export));
    }
    out.push_str("#ifndef GUEST_HLE_GENERATED_INC\n");
    out.push_str("#define GUEST_HLE_GENERATED_INC\n");

    for rule in rules {
        out.push_str(rule.implementation);
    }

    out.push_str("\ninline recomp_func_t resolveGeneratedHle(const std::string& dll, const std::string& name) {\n");
    for rule in rules {
        out.push_str(&format!(
            "    if (dll == \"{}\" && name == \"{}\")\n        return forge_{}_impl;\n",
            rule.dll, rule.export, rule.export
        ));
    }
    out.push_str("    return nullptr;\n}\n");

    if rules.is_empty() {
        out.push_str("\ninline void testGeneratedHle() {}\n");
    } else {
        out.push_str("\ninline uint32_t forge_test_import(const char* name) {\n");
        out.push_str("    const std::string full(name);\n");
        out.push_str("    for (uint32_t i = 0; i < imports.size(); ++i)\n");
        out.push_str("        if (imports[i].name == full)\n");
        out.push_str("            return importBase + i * 16u;\n");
        out.push_str("    throw GuestStop(\"generated HLE test import unavailable: \" + full);\n");
        out.push_str("}\n\n");
        out.push_str("inline void testGeneratedHle() {\n");
        for rule in rules {
            out.push_str(rule.test);
        }
        out.push_str("}\n");
    }
    out.push_str("#endif\n");
    out
}

struct FixPlanInput<'a> {
    index_dir: &'a Path,
    project: &'a Path,
    findings: &'a crate::forge_audit::Findings,
    rules: &'a [SafeRule],
    output: &'a Path,
    applied: bool,
    missing_before: usize,
    missing_after: usize,
}

fn write_fix_plan(input: FixPlanInput<'_>) -> io::Result<()> {
    let FixPlanInput {
        index_dir,
        project,
        findings,
        rules,
        output,
        applied,
        missing_before,
        missing_after,
    } = input;
    let active: HashSet<String> = rules
        .iter()
        .map(|rule| format!("{}!{}", rule.dll, rule.export))
        .collect();
    let mut plan = String::new();
    plan.push_str("# Forge fix plan\n\n");
    plan.push_str(&format!("- Project: `{}`\n", project.display()));
    plan.push_str(&format!("- Generated file: `{}`\n", output.display()));
    plan.push_str(&format!(
        "- Applied: {}\n",
        if applied { "yes" } else { "no (dry-run)" }
    ));
    plan.push_str(&format!(
        "- Missing imports: {} -> {}\n",
        missing_before, missing_after
    ));
    plan.push_str(&format!("- Safe HLE rules active: {}\n\n", rules.len()));

    plan.push_str("## Generated safe HLE rules\n\n");
    if rules.is_empty() {
        plan.push_str("- none\n");
    } else {
        for rule in rules {
            plan.push_str(&format!(
                "- `{}!{}`: deterministic side-effect-free translation with runtime self-test\n",
                rule.dll, rule.export
            ));
        }
    }

    plan.push_str("\n## Missing imports left for review\n\n");
    let mut remaining = 0;
    for (slot, name, refs) in &findings.missing_imports {
        if active.contains(name) {
            continue;
        }
        remaining += 1;
        plan.push_str(&format!(
            "- `0x{slot:08x}` `{name}` refs={refs}: no safe rule; inspect callers before HLE\n"
        ));
    }
    if remaining == 0 {
        plan.push_str("- none\n");
    }

    plan.push_str("\n## Other findings (mapped, not auto-patched)\n\n");
    if !findings.missing_overrides.is_empty() {
        for site in &findings.missing_overrides {
            plan.push_str(&format!(
                "- missing override `0x{:08x}` ({}:{})\n",
                site.function, site.file, site.line
            ));
        }
    } else {
        plan.push_str(&format!(
            "- overrides: {} expected stubs covered, 0 missing\n",
            findings.expected_override_stubs.len()
        ));
    }
    for group in &findings.unsupported_by_reason {
        plan.push_str(&format!(
            "- unsupported `{}`: {} sites / {} functions -> reachability/analysis task\n",
            group.reason, group.sites, group.functions
        ));
    }
    plan.push_str(&format!(
        "- traps: {}, excluded: {}, suspicious boundaries: {}\n",
        findings.traps.len(),
        findings.excluded.len(),
        findings.suspicious_boundaries.len()
    ));

    plan.push_str("\n## Verification gates\n\n");
    plan.push_str(
        "1. Compile the cartridge/runtime (`cmake --build build` or project equivalent).\n",
    );
    plan.push_str("2. Run static QA (`scripts/qa_static.sh`) and unit tests (`ctest`).\n");
    plan.push_str("3. Re-run `haldx-forge index --project .` and confirm missing imports decreased without new override gaps.\n");
    plan.push_str("4. Runtime boot self-test: `testGeneratedHle()` is called by the cartridge after import binding.\n");
    plan.push_str("5. Gameplay QA remains manual: validating that the lifted paths actually execute the new HLE still needs a user game run.\n");
    fs::write(index_dir.join("fix_plan.md"), plan)?;

    let mut json = String::new();
    json.push_str("{\n");
    json.push_str(&format!("  \"applied\": {},\n", applied));
    json.push_str(&format!(
        "  \"generated_file\": \"{}\",\n",
        escape_json(&output.display().to_string())
    ));
    json.push_str(&format!(
        "  \"missing_imports_before\": {},\n",
        missing_before
    ));
    json.push_str(&format!(
        "  \"missing_imports_after\": {},\n",
        missing_after
    ));
    json.push_str("  \"safe_rules\": [");
    for (i, rule) in rules.iter().enumerate() {
        if i > 0 {
            json.push_str(", ");
        }
        json.push_str(&format!(
            "\"{}!{}\"",
            escape_json(rule.dll),
            escape_json(rule.export)
        ));
    }
    json.push_str("],\n  \"remaining_missing_imports\": [");
    let mut first = true;
    for (slot, name, refs) in &findings.missing_imports {
        if active.contains(name) {
            continue;
        }
        if !first {
            json.push_str(", ");
        }
        first = false;
        json.push_str(&format!(
            "{{\"slot\": \"0x{slot:08x}\", \"name\": \"{}\", \"refs\": {refs}}}",
            escape_json(name)
        ));
    }
    json.push_str("],\n  \"missing_overrides\": ");
    json.push_str(&findings.missing_overrides.len().to_string());
    json.push_str(",\n  \"unsupported\": [");
    for (i, group) in findings.unsupported_by_reason.iter().enumerate() {
        if i > 0 {
            json.push_str(", ");
        }
        json.push_str(&format!(
            "{{\"reason\": \"{}\", \"sites\": {}, \"functions\": {}}}",
            escape_json(&group.reason),
            group.sites,
            group.functions
        ));
    }
    json.push_str("],\n  \"traps\": ");
    json.push_str(&findings.traps.len().to_string());
    json.push_str(",\n  \"excluded\": ");
    json.push_str(&findings.excluded.len().to_string());
    json.push_str(",\n  \"suspicious_boundaries\": ");
    json.push_str(&findings.suspicious_boundaries.len().to_string());
    json.push_str("\n}\n");
    fs::write(index_dir.join("fix_plan.json"), json)
}

/// Generates the safe HLE include for findings and writes the fix plan.
/// With `apply == true` installs `runtime/guest_hle_generated.inc` in the
/// project and refreshes audit outputs; otherwise leaves a candidate under
/// `work/forge/generated/`.
pub fn fix_project(project: &Path, index_dir: &Path, apply: bool) -> io::Result<FixSummary> {
    let (findings, _, _) = collect_findings(project, index_dir)?;
    let imports: Vec<String> = read_imports(&index_dir.join("imports.tsv"))?
        .into_iter()
        .map(|(_, name)| name)
        .collect();
    let imported: HashSet<String> = imports.into_iter().collect();
    let missing: HashSet<String> = findings
        .missing_imports
        .iter()
        .map(|(_, name, _)| name.clone())
        .collect();

    let generated_path = project.join(GENERATED_FILE);
    let previous_rules = if apply {
        existing_rule_names(&generated_path)?
    } else {
        existing_rule_names(&index_dir.join("generated/guest_hle_generated.inc"))?
    };

    let mut active: Vec<SafeRule> = SAFE_RULES
        .iter()
        .copied()
        .filter(|rule| {
            let full = format!("{}!{}", rule.dll, rule.export);
            imported.contains(&full) && (missing.contains(&full) || previous_rules.contains(&full))
        })
        .collect();
    active.sort_by(|a, b| a.dll.cmp(b.dll).then_with(|| a.export.cmp(b.export)));

    let source = render_generated_source(&active);
    let output = if apply {
        generated_path.clone()
    } else {
        index_dir.join("generated").join("guest_hle_generated.inc")
    };
    if let Some(parent) = output.parent() {
        fs::create_dir_all(parent)?;
    }
    fs::write(&output, &source)?;

    let missing_before = findings.missing_imports.len();
    let mut missing_after = missing_before;
    let mut final_findings = findings;
    if apply {
        let audit = crate::forge_audit::audit_project(project, index_dir)?;
        missing_after = audit.missing_imports;
        let (refreshed, _, _) = collect_findings(project, index_dir)?;
        final_findings = refreshed;
    }
    write_fix_plan(FixPlanInput {
        index_dir,
        project,
        findings: &final_findings,
        rules: &active,
        output: &output,
        applied: apply,
        missing_before,
        missing_after,
    })?;

    let unsupported_families = final_findings.unsupported_by_reason.len();
    Ok(FixSummary {
        generated_rules: active.len(),
        applied: apply,
        missing_imports_before: missing_before,
        missing_imports_after: missing_after,
        missing_overrides: final_findings.missing_overrides.len(),
        unsupported_families,
        suspicious_boundaries: final_findings.suspicious_boundaries.len(),
        output,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "haldx-forge-fix-{}-{}-{}",
            name,
            std::process::id(),
            SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .expect("clock")
                .as_nanos()
        ));
        fs::create_dir_all(&dir).expect("create temp dir");
        dir
    }

    fn fixture(name: &str) -> (PathBuf, PathBuf) {
        let project = temp_dir(name);
        let index = project.join("work/forge");
        fs::create_dir_all(&index).expect("index dir");
        fs::create_dir_all(project.join("runtime")).expect("runtime dir");
        fs::write(
            project.join("runtime/guest_runtime.cpp"),
            "#include \"guest_hle_generated.inc\"\n",
        )
        .expect("runtime stub");
        fs::write(
            index.join("symbols.tsv"),
            "00401000\trecomp_0000.c\t1\t10\t10\t0\t0\t0\n",
        )
        .expect("symbols");
        fs::write(index.join("unimplemented.tsv"), "").expect("unimplemented");
        fs::write(
            index.join("xrefs.tsv"),
            "007831f8\taddr\t00401000\trecomp_0000.c\t5\n00783004\taddr\t00401000\trecomp_0000.c\t6\n",
        )
        .expect("xrefs");
        fs::write(
            index.join("imports.tsv"),
            "00783004\tkernel32.dll!MysteryApi\n007831f8\tkernel32.dll!lstrcmpiA\n",
        )
        .expect("imports");
        (project, index)
    }

    #[test]
    fn generates_only_safe_rules_and_keeps_unmatched_review() {
        let (project, index) = fixture("dryrun");
        let summary = fix_project(&project, &index, false).expect("fix");
        assert_eq!(summary.generated_rules, 1);
        assert_eq!(summary.missing_imports_before, 2);
        assert_eq!(summary.missing_imports_after, 2);
        assert!(summary.output.exists());
        let source =
            fs::read_to_string(index.join("generated/guest_hle_generated.inc")).expect("generated");
        assert!(source.contains("// forge-rule: kernel32.dll!lstrcmpiA"));
        assert!(source.contains("forge_lstrcmpiA_impl"));
        assert!(source.contains("testGeneratedHle"));
        assert!(!source.contains("MysteryApi"));
        let plan = fs::read_to_string(index.join("fix_plan.md")).expect("plan");
        assert!(plan.contains("kernel32.dll!MysteryApi"));
        assert!(plan.contains("no safe rule"));
        fs::remove_dir_all(project).expect("cleanup");
    }

    #[test]
    fn apply_is_idempotent_and_refreshes_audit() {
        let (project, index) = fixture("apply");
        let first = fix_project(&project, &index, true).expect("fix apply");
        assert_eq!(first.generated_rules, 1);
        assert_eq!(first.missing_imports_before, 2);
        assert_eq!(first.missing_imports_after, 1);
        assert!(project.join(GENERATED_FILE).exists());
        let second = fix_project(&project, &index, true).expect("fix reapply");
        assert_eq!(second.generated_rules, 1);
        assert_eq!(second.missing_imports_after, 1);
        let source = fs::read_to_string(project.join(GENERATED_FILE)).expect("generated");
        assert_eq!(
            source.matches("inline void forge_lstrcmpiA_impl()").count(),
            1
        );
        fs::remove_dir_all(project).expect("cleanup");
    }
}
