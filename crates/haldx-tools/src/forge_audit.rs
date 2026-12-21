// SPDX-License-Identifier: MIT
//! Rule-based automatic audit over a `haldx-forge` index and project sources.
//!
//! It classifies the raw index into actionable findings (`unsupported
//! instructions`, `missing overrides`, `trap sites`, suspicious function
//! boundaries, import coverage and hot call targets) and writes
//! `findings.json`, `map.md` and `tasks.md` next to the index. The mechanism
//! is game-agnostic; game facts stay in the project being inspected.

use std::collections::{BTreeMap, HashMap, HashSet};
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, BufWriter, Write};
use std::path::{Path, PathBuf};

use crate::forge::{escape_json, hex8, parse_hex_u32};

#[derive(Debug, Clone, Default)]
pub struct AuditSummary {
    pub unsupported_sites: usize,
    pub unsupported_functions: usize,
    pub expected_override_stubs: usize,
    pub missing_overrides: usize,
    pub trap_sites: usize,
    pub excluded_sites: usize,
    pub suspicious_boundaries: usize,
    pub missing_imports: usize,
    pub hot_call_targets: usize,
}

#[derive(Debug, Clone)]
pub(crate) struct Symbol {
    address: u32,
    file: String,
    start_line: u64,
    end_line: u64,
    lines: u64,
}

#[derive(Debug, Clone)]
pub(crate) struct UnimplementedSite {
    pub(crate) site: u32,
    pub(crate) reason: String,
    pub(crate) function: u32,
    pub(crate) file: String,
    pub(crate) line: u64,
}

type SuspiciousBoundary = (u32, String, u64, u64);
type HotCall = (u32, u64, Option<Symbol>);
type DllCount = (String, usize);

#[derive(Debug, Clone)]
pub(crate) struct UnsupportedFunction {
    address: u32,
    sites: usize,
    direct_calls: u64,
    data_refs: u64,
}

#[derive(Debug, Clone)]
pub(crate) struct UnsupportedGroup {
    pub(crate) reason: String,
    pub(crate) sites: usize,
    pub(crate) functions: usize,
    pub(crate) top: Vec<UnsupportedFunction>,
}

#[derive(Debug, Clone, Default)]
pub(crate) struct Findings {
    pub(crate) unsupported_by_reason: Vec<UnsupportedGroup>,
    pub(crate) expected_override_stubs: Vec<UnimplementedSite>,
    pub(crate) missing_overrides: Vec<UnimplementedSite>,
    pub(crate) traps: Vec<UnimplementedSite>,
    pub(crate) excluded: Vec<UnimplementedSite>,
    pub(crate) suspicious_boundaries: Vec<SuspiciousBoundary>,
    pub(crate) missing_imports: Vec<(u32, String, u64)>,
    pub(crate) hot_called: Vec<HotCall>,
}

fn read_symbols(path: &Path) -> io::Result<Vec<Symbol>> {
    let reader = BufReader::new(File::open(path)?);
    let mut out = Vec::new();
    for line in reader.lines() {
        let line = line?;
        let fields: Vec<&str> = line.split('\t').collect();
        if fields.len() != 8 {
            continue;
        }
        let Some(address) = parse_hex_u32(fields[0]) else {
            continue;
        };
        let Ok(start_line) = fields[2].parse::<u64>() else {
            continue;
        };
        let Ok(end_line) = fields[3].parse::<u64>() else {
            continue;
        };
        let Ok(lines) = fields[4].parse::<u64>() else {
            continue;
        };
        out.push(Symbol {
            address,
            file: fields[1].to_string(),
            start_line,
            end_line,
            lines,
        });
    }
    Ok(out)
}

fn read_unimplemented(path: &Path) -> io::Result<Vec<UnimplementedSite>> {
    let reader = BufReader::new(File::open(path)?);
    let mut out = Vec::new();
    for line in reader.lines() {
        let line = line?;
        let fields: Vec<&str> = line.split('\t').collect();
        if fields.len() != 5 {
            continue;
        }
        let Some(site) = parse_hex_u32(fields[0]) else {
            continue;
        };
        let Some(function) = parse_hex_u32(fields[2]) else {
            continue;
        };
        let Ok(line_number) = fields[4].parse::<u64>() else {
            continue;
        };
        out.push(UnimplementedSite {
            site,
            reason: fields[1].to_string(),
            function,
            file: fields[3].to_string(),
            line: line_number,
        });
    }
    Ok(out)
}

pub(crate) fn read_imports(path: &Path) -> io::Result<Vec<(u32, String)>> {
    let reader = BufReader::new(File::open(path)?);
    let mut out = Vec::new();
    for line in reader.lines() {
        let line = line?;
        let Some((slot, name)) = line.split_once('\t') else {
            continue;
        };
        let Some(slot) = parse_hex_u32(slot) else {
            continue;
        };
        out.push((slot, name.trim().to_string()));
    }
    Ok(out)
}

fn collect_source_files(root: &Path, out: &mut Vec<PathBuf>) {
    let Ok(entries) = fs::read_dir(root) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            let name = path
                .file_name()
                .and_then(|name| name.to_str())
                .unwrap_or("");
            if matches!(
                name,
                "gen" | "work" | "build" | "scratch" | "target" | ".git"
            ) {
                continue;
            }
            collect_source_files(&path, out);
        } else if let Some(extension) = path.extension().and_then(|ext| ext.to_str()) {
            if matches!(extension, "c" | "cc" | "cpp" | "h" | "hpp" | "inc") {
                out.push(path);
            }
        }
    }
}

fn project_source_facts(project: &Path) -> io::Result<(HashSet<String>, HashSet<u32>)> {
    let mut files = Vec::new();
    for dir in ["runtime", "linux", "android", "src"] {
        collect_source_files(&project.join(dir), &mut files);
    }
    let mut identifiers: HashSet<String> = HashSet::new();
    let mut override_addresses: HashSet<u32> = HashSet::new();
    for path in files {
        let Ok(text) = fs::read_to_string(&path) else {
            continue;
        };
        let name = path
            .file_name()
            .and_then(|name| name.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        for line in text.lines() {
            let mut current = String::new();
            for ch in line.chars() {
                if ch.is_ascii_alphanumeric() || ch == '_' {
                    current.push(ch);
                } else {
                    if !current.is_empty() {
                        identifiers.insert(std::mem::take(&mut current));
                    }
                }
            }
            if !current.is_empty() {
                identifiers.insert(current);
            }
            if name.contains("override") && line.contains("0x") {
                for token in line.split(|c: char| !(c.is_ascii_hexdigit() || c == 'x' || c == 'X'))
                {
                    if let Some(address) = parse_hex_u32(token) {
                        if address >= 0x0001_0000 {
                            override_addresses.insert(address);
                        }
                    }
                }
            }
        }
    }
    Ok((identifiers, override_addresses))
}

fn find_suspicious_boundaries(symbols: &[Symbol]) -> Vec<SuspiciousBoundary> {
    let mut sorted = symbols.to_vec();
    sorted.sort_by_key(|symbol| symbol.address);
    let mut suspicious = Vec::new();
    for pair in sorted.windows(2) {
        let current = &pair[0];
        let next = &pair[1];
        if next.address <= current.address {
            continue;
        }
        let span = u64::from(next.address - current.address);
        if current.lines >= 2000 && current.lines > span.saturating_mul(4) {
            suspicious.push((current.address, current.file.clone(), current.lines, span));
        }
    }
    suspicious.sort_by(|a, b| b.2.cmp(&a.2).then(a.0.cmp(&b.0)));
    suspicious.truncate(30);
    suspicious
}

pub(crate) fn collect_findings(
    project: &Path,
    index_dir: &Path,
) -> io::Result<(Findings, Vec<Symbol>, Vec<DllCount>)> {
    let symbols = read_symbols(&index_dir.join("symbols.tsv"))?;
    let unimplemented = read_unimplemented(&index_dir.join("unimplemented.tsv"))?;
    let imports = read_imports(&index_dir.join("imports.tsv"))?;
    let (identifiers, override_addresses) = project_source_facts(project)?;

    let symbol_by_address: HashMap<u32, Symbol> = symbols
        .iter()
        .cloned()
        .map(|symbol| (symbol.address, symbol))
        .collect();

    let mut call_counts: HashMap<u32, u64> = HashMap::new();
    let mut addr_counts: HashMap<u32, u64> = HashMap::new();
    let reader = BufReader::new(File::open(index_dir.join("xrefs.tsv"))?);
    for line in reader.lines() {
        let line = line?;
        let mut fields = line.split('\t');
        let Some(target) = fields.next().and_then(parse_hex_u32) else {
            continue;
        };
        match fields.next() {
            Some("call") => *call_counts.entry(target).or_insert(0) += 1,
            Some("addr") => *addr_counts.entry(target).or_insert(0) += 1,
            _ => {}
        }
    }

    let mut findings = Findings::default();
    let mut unsupported_groups: BTreeMap<String, Vec<UnimplementedSite>> = BTreeMap::new();
    for site in &unimplemented {
        let reason = site.reason.split_whitespace().next().unwrap_or("unknown");
        if reason == "override" {
            if override_addresses.contains(&site.function) {
                findings.expected_override_stubs.push(site.clone());
            } else {
                findings.missing_overrides.push(site.clone());
            }
        } else if reason == "int" {
            findings.traps.push(site.clone());
        } else if reason == "excluded:" || site.reason.starts_with("excluded") {
            findings.excluded.push(site.clone());
        } else {
            unsupported_groups
                .entry(reason.to_string())
                .or_default()
                .push(site.clone());
        }
    }
    for (reason, sites) in unsupported_groups {
        let mut counts: HashMap<u32, usize> = HashMap::new();
        for site in &sites {
            *counts.entry(site.function).or_insert(0) += 1;
        }
        let mut top: Vec<UnsupportedFunction> = counts
            .iter()
            .map(|(address, sites)| UnsupportedFunction {
                address: *address,
                sites: *sites,
                direct_calls: *call_counts.get(address).unwrap_or(&0),
                data_refs: *addr_counts.get(address).unwrap_or(&0),
            })
            .collect();
        top.sort_by(|a, b| {
            b.direct_calls
                .cmp(&a.direct_calls)
                .then(b.sites.cmp(&a.sites))
                .then(a.address.cmp(&b.address))
        });
        top.truncate(20);
        findings.unsupported_by_reason.push(UnsupportedGroup {
            reason,
            sites: sites.len(),
            functions: counts.len(),
            top,
        });
    }

    findings.suspicious_boundaries = find_suspicious_boundaries(&symbols);

    for (slot, name) in &imports {
        let function = name.split('!').nth(1).unwrap_or(name);
        if !function.starts_with("ordinal_") && !identifiers.contains(function) {
            findings.missing_imports.push((
                *slot,
                name.clone(),
                *addr_counts.get(slot).unwrap_or(&0),
            ));
        }
    }
    findings
        .missing_imports
        .sort_by(|a, b| b.2.cmp(&a.2).then(a.1.cmp(&b.1)));

    let mut hot: Vec<(u32, u64)> = call_counts.into_iter().collect();
    hot.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
    hot.truncate(20);
    findings.hot_called = hot
        .into_iter()
        .map(|(address, count)| {
            let symbol = symbol_by_address.get(&address).cloned();
            (address, count, symbol)
        })
        .collect();

    let mut dll_counts: BTreeMap<String, usize> = BTreeMap::new();
    for (_, name) in imports {
        let dll = name
            .split('!')
            .next()
            .unwrap_or("unknown")
            .to_ascii_lowercase();
        *dll_counts.entry(dll).or_insert(0) += 1;
    }
    Ok((findings, symbols, dll_counts.into_iter().collect()))
}

fn write_findings_json(path: &Path, findings: &Findings) -> io::Result<()> {
    let mut out = BufWriter::new(File::create(path)?);
    writeln!(out, "{{")?;
    writeln!(out, "  \"unsupported\": [")?;
    for (index, group) in findings.unsupported_by_reason.iter().enumerate() {
        let comma = if index + 1 == findings.unsupported_by_reason.len() {
            ""
        } else {
            ","
        };
        write!(
            out,
            "    {{\"reason\": \"{}\", \"sites\": {}, \"functions\": {}, \"top_functions\": [",
            escape_json(&group.reason),
            group.sites,
            group.functions
        )?;
        for (i, function) in group.top.iter().enumerate() {
            if i > 0 {
                write!(out, ", ")?;
            }
            write!(
                out,
                "{{\"address\": \"0x{}\", \"sites\": {}, \"direct_calls\": {}, \"data_refs\": {}}}",
                hex8(function.address),
                function.sites,
                function.direct_calls,
                function.data_refs
            )?;
        }
        writeln!(out, "]}}{comma}")?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"expected_override_stubs\": [")?;
    for (i, site) in findings.expected_override_stubs.iter().enumerate() {
        let comma = if i + 1 == findings.expected_override_stubs.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"function\": \"0x{}\", \"file\": \"{}\", \"line\": {}}}{}",
            hex8(site.function),
            escape_json(&site.file),
            site.line,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"missing_overrides\": [")?;
    for (i, site) in findings.missing_overrides.iter().enumerate() {
        let comma = if i + 1 == findings.missing_overrides.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"function\": \"0x{}\", \"file\": \"{}\", \"line\": {}}}{}",
            hex8(site.function),
            escape_json(&site.file),
            site.line,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"traps\": [")?;
    for (i, site) in findings.traps.iter().enumerate() {
        let comma = if i + 1 == findings.traps.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"site\": \"0x{}\", \"function\": \"0x{}\", \"reason\": \"{}\", \"file\": \"{}\", \"line\": {}}}{}",
            hex8(site.site),
            hex8(site.function),
            escape_json(&site.reason),
            escape_json(&site.file),
            site.line,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"suspicious_boundaries\": [")?;
    for (i, (address, file, lines, span)) in findings.suspicious_boundaries.iter().enumerate() {
        let comma = if i + 1 == findings.suspicious_boundaries.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"function\": \"0x{}\", \"file\": \"{}\", \"lines\": {}, \"next_span_bytes\": {}}}{}",
            hex8(*address),
            escape_json(file),
            lines,
            span,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"missing_imports\": [")?;
    for (i, (slot, name, refs)) in findings.missing_imports.iter().enumerate() {
        let comma = if i + 1 == findings.missing_imports.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"slot\": \"0x{}\", \"name\": \"{}\", \"refs\": {}}}{}",
            hex8(*slot),
            escape_json(name),
            refs,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"hot_called\": [")?;
    for (i, (address, count, symbol)) in findings.hot_called.iter().enumerate() {
        let comma = if i + 1 == findings.hot_called.len() {
            ""
        } else {
            ","
        };
        let location = symbol
            .as_ref()
            .map(|s| format!("{}:{}-{}", s.file, s.start_line, s.end_line))
            .unwrap_or_else(|| "unknown".to_string());
        writeln!(
            out,
            "    {{\"function\": \"0x{}\", \"calls\": {}, \"location\": \"{}\"}}{}",
            hex8(*address),
            count,
            escape_json(&location),
            comma
        )?;
    }
    writeln!(out, "  ]")?;
    writeln!(out, "}}")?;
    out.flush()
}

fn write_map_md(
    path: &Path,
    project: &Path,
    findings: &Findings,
    symbols: &[Symbol],
    dll_counts: &[DllCount],
    imports_total: usize,
) -> io::Result<()> {
    let mut out = String::new();
    out.push_str("# Automatic Forge map\n\n");
    out.push_str(&format!("- Project: `{}`\n", project.display()));
    out.push_str(&format!("- Lifted functions indexed: {}\n", symbols.len()));
    out.push_str(&format!(
        "- Unimplemented sites: {}\n",
        findings.expected_override_stubs.len()
            + findings.missing_overrides.len()
            + findings.traps.len()
            + findings.excluded.len()
            + findings
                .unsupported_by_reason
                .iter()
                .map(|group| group.sites)
                .sum::<usize>()
    ));
    out.push_str(&format!("- Imports: {imports_total}\n\n"));

    out.push_str("## Imports by DLL\n\n");
    for (dll, count) in dll_counts {
        out.push_str(&format!("- `{dll}`: {count}\n"));
    }
    out.push_str("\n## Unsupported instruction families\n\n");
    for group in &findings.unsupported_by_reason {
        out.push_str(&format!(
            "- `{}`: {} sites in {} functions; top: ",
            group.reason, group.sites, group.functions
        ));
        let listed: Vec<String> = group
            .top
            .iter()
            .take(8)
            .map(|function| {
                format!(
                    "0x{} ({} sites, {} direct calls, {} data refs)",
                    hex8(function.address),
                    function.sites,
                    function.direct_calls,
                    function.data_refs
                )
            })
            .collect();
        out.push_str(&listed.join(", "));
        out.push('\n');
    }
    if findings.unsupported_by_reason.is_empty() {
        out.push_str("- none\n");
    }
    out.push_str("\n## Override stubs\n\n");
    out.push_str(&format!(
        "- Expected/provided by runtime overrides: {}\n",
        findings.expected_override_stubs.len()
    ));
    out.push_str(&format!(
        "- Missing overrides: {}\n",
        findings.missing_overrides.len()
    ));
    for site in findings.missing_overrides.iter().take(20) {
        out.push_str(&format!(
            "  - `0x{}` ({}:{})\n",
            hex8(site.function),
            site.file,
            site.line
        ));
    }
    out.push_str("\n## Trap / excluded sites\n\n");
    out.push_str(&format!(
        "- `int` traps: {}\n- excluded/non-code: {}\n",
        findings.traps.len(),
        findings.excluded.len()
    ));
    out.push_str("\n## Suspicious function boundaries\n\n");
    if findings.suspicious_boundaries.is_empty() {
        out.push_str("- none\n");
    } else {
        for (address, file, lines, span) in findings.suspicious_boundaries.iter().take(15) {
            out.push_str(&format!(
                "- `0x{}` {}: {lines} lifted lines across a {span}-byte next-symbol span\n",
                hex8(*address),
                file
            ));
        }
    }
    out.push_str("\n## Hot called functions\n\n");
    for (address, count, symbol) in findings.hot_called.iter().take(15) {
        let location = symbol
            .as_ref()
            .map(|s| format!("{}:{}-{}", s.file, s.start_line, s.end_line))
            .unwrap_or_else(|| "unknown".to_string());
        out.push_str(&format!(
            "- `0x{}`: {count} call sites ({location})\n",
            hex8(*address)
        ));
    }
    out.push_str("\n## Imports not seen in project source\n\n");
    if findings.missing_imports.is_empty() {
        out.push_str("- none\n");
    } else {
        for (slot, name, refs) in findings.missing_imports.iter().take(30) {
            out.push_str(&format!("- `0x{}` `{name}` refs={refs}\n", hex8(*slot)));
        }
    }
    fs::write(path, out)
}

fn write_tasks_md(path: &Path, findings: &Findings) -> io::Result<()> {
    let mut out = String::new();
    out.push_str("# Automatic Forge tasks\n\n");
    out.push_str("Generated by `haldx-forge audit`. Verify reachability and runtime behavior before patching.\n\n");
    out.push_str("1. **Resolve missing overrides**\n");
    if findings.missing_overrides.is_empty() {
        out.push_str("   - none\n");
    } else {
        for site in &findings.missing_overrides {
            out.push_str(&format!(
                "   - [ ] `0x{}` ({}:{}): add/ship native override or intentionally classify.\n",
                hex8(site.function),
                site.file,
                site.line
            ));
        }
    }
    out.push_str("2. **Verify unsupported instruction paths**\n");
    for group in &findings.unsupported_by_reason {
        let start = group
            .top
            .first()
            .map(|function| {
                format!(
                    "0x{} ({} direct calls)",
                    hex8(function.address),
                    function.direct_calls
                )
            })
            .unwrap_or_else(|| "unknown".into());
        out.push_str(&format!(
            "   - [ ] `{}`: {} sites / {} funcs; start with {start}.\n",
            group.reason, group.sites, group.functions
        ));
    }
    out.push_str("3. **Review suspicious lifted function boundaries**\n");
    for (address, file, lines, span) in findings.suspicious_boundaries.iter().take(10) {
        out.push_str(&format!(
            "   - [ ] `0x{}` {} ({lines} lines / {span} bytes): inspect lift sizes and function recovery.\n",
            hex8(*address),
            file
        ));
    }
    out.push_str("4. **Check imports missing from project source/HLE**\n");
    if findings.missing_imports.is_empty() {
        out.push_str("   - none\n");
    } else {
        for (_, name, refs) in findings.missing_imports.iter().take(20) {
            out.push_str(&format!(
                "   - [ ] `{name}` (refs={refs}): confirm HLE handling or add stub.\n"
            ));
        }
    }
    out.push_str("5. **Profile hot called functions before overriding**\n");
    for (address, count, symbol) in findings.hot_called.iter().take(10) {
        let location = symbol
            .as_ref()
            .map(|s| format!("{}:{}-{}", s.file, s.start_line, s.end_line))
            .unwrap_or_else(|| "unknown".to_string());
        out.push_str(&format!(
            "   - [ ] `0x{}` ({count} call sites, {location}).\n",
            hex8(*address)
        ));
    }
    fs::write(path, out)
}

/// Runs the rule-based audit and writes `findings.json`, `map.md` and
/// `tasks.md` into `index_dir`.
pub fn audit_project(project: &Path, index_dir: &Path) -> io::Result<AuditSummary> {
    let (findings, symbols, dll_counts) = collect_findings(project, index_dir)?;
    let imports = read_imports(&index_dir.join("imports.tsv"))?;
    write_findings_json(&index_dir.join("findings.json"), &findings)?;
    write_map_md(
        &index_dir.join("map.md"),
        project,
        &findings,
        &symbols,
        &dll_counts,
        imports.len(),
    )?;
    write_tasks_md(&index_dir.join("tasks.md"), &findings)?;
    let unsupported_sites: usize = findings.unsupported_by_reason.iter().map(|g| g.sites).sum();
    let unsupported_functions = findings
        .unsupported_by_reason
        .iter()
        .map(|g| g.functions)
        .sum();
    Ok(AuditSummary {
        unsupported_sites,
        unsupported_functions,
        expected_override_stubs: findings.expected_override_stubs.len(),
        missing_overrides: findings.missing_overrides.len(),
        trap_sites: findings.traps.len(),
        excluded_sites: findings.excluded.len(),
        suspicious_boundaries: findings.suspicious_boundaries.len(),
        missing_imports: findings.missing_imports.len(),
        hot_call_targets: findings.hot_called.len(),
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "haldx-forge-audit-{}-{}-{}",
            name,
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .expect("clock")
                .as_nanos()
        ));
        fs::create_dir_all(&dir).expect("create temp dir");
        dir
    }

    #[test]
    fn audit_classifies_overrides_traps_imports_and_boundaries() {
        let project = temp_dir("project");
        let index = project.join("work/forge");
        fs::create_dir_all(&index).expect("index dir");
        fs::create_dir_all(project.join("runtime")).expect("runtime dir");
        fs::write(
            project.join("runtime/overrides.c"),
            "static const ov_t table[] = { { 0x006F5FC5u, ov_is_cyrix } };\n",
        )
        .expect("override source");
        fs::write(
            index.join("symbols.tsv"),
            "00401000\trecomp_0000.c\t1\t3000\t3000\t0\t0\t0\n00401100\trecomp_0000.c\t3001\t3002\t2\t0\t0\t0\n",
        )
        .expect("symbols");
        fs::write(
            index.join("unimplemented.tsv"),
            "006f5fc5\toverride missing\t006f5fc5\trecomp_0050.c\t10\n0075cfd0\toverride missing\t0075cfd0\trecomp_0057.c\t20\n00769dba\tint 6\t00769dba\trecomp_0059.c\t30\n0068e6ae\t3dnow pfmul mm2, mm1\t0068e67c\trecomp_0043.c\t40\n",
        )
        .expect("unimplemented");
        fs::write(
            index.join("xrefs.tsv"),
            "0068e67c\tcall\t006713a1\trecomp_0040.c\t5\n0075cfd0\tcall\t006713a1\trecomp_0040.c\t6\n00783004\taddr\t00401000\trecomp_0000.c\t7\n",
        )
        .expect("xrefs");
        fs::write(
            index.join("imports.tsv"),
            "00783000\tkernel32.dll!Sleep\n00783004\tkernel32.dll!UnknownApi\n",
        )
        .expect("imports");
        fs::write(
            project.join("runtime/kernel.c"),
            "int f(void){ return Sleep(0); }\n",
        )
        .expect("kernel source");

        let summary = audit_project(&project, &index).expect("audit");
        assert_eq!(summary.expected_override_stubs, 1);
        assert_eq!(summary.missing_overrides, 1);
        assert_eq!(summary.trap_sites, 1);
        assert_eq!(summary.unsupported_sites, 1);
        assert_eq!(summary.unsupported_functions, 1);
        assert_eq!(summary.suspicious_boundaries, 1);
        assert_eq!(summary.missing_imports, 1);
        assert_eq!(summary.hot_call_targets, 2);
        assert!(index.join("findings.json").exists());
        let map = fs::read_to_string(index.join("map.md")).expect("map");
        assert!(map.contains("3dnow"));
        assert!(map.contains("UnknownApi` refs=1"));
        let tasks = fs::read_to_string(index.join("tasks.md")).expect("tasks");
        assert!(tasks.contains("0x0075cfd0"));
        fs::remove_dir_all(project).expect("cleanup");
    }
}
