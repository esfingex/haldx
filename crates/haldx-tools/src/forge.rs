// SPDX-License-Identifier: MIT
//! Static index and report over a lifted C project (`gen/recomp_*.c`).
//!
//! This is the first reusable building block of the `haldx-forge` host-side
//! pipeline: it does not execute the cartridge or know about any specific
//! game. Given a project directory with a lift output (`gen/` by default), it
//! writes a compact manifest plus queryable symbol/xref/unimplemented tables
//! so developers can inspect addresses without reading 9M lines of
//! lifted C.

use std::collections::{BTreeMap, HashMap};
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, BufWriter, Write};
use std::path::{Path, PathBuf};

/// Options for building the Forge index.
#[derive(Debug, Clone)]
pub struct IndexOptions {
    pub project: PathBuf,
    pub lift_dir: PathBuf,
    pub out_dir: PathBuf,
}

impl IndexOptions {
    pub fn for_project(project: impl Into<PathBuf>) -> Self {
        let project = project.into();
        Self {
            lift_dir: project.join("gen"),
            out_dir: project.join("work").join("forge"),
            project,
        }
    }
}

/// Machine-readable result of a completed index run.
#[derive(Debug, Clone, Default)]
pub struct IndexSummary {
    pub files: usize,
    pub functions: usize,
    pub lines: u64,
    pub xrefs: u64,
    pub calls: u64,
    pub imports: usize,
    pub unimplemented: usize,
    pub largest_functions: Vec<(u32, String, u64)>,
    pub top_referenced: Vec<(u32, u64)>,
    pub top_called: Vec<(u32, u64)>,
    pub dll_counts: Vec<(String, usize)>,
    pub unimpl_reasons: Vec<(String, usize)>,
}

#[derive(Debug)]
struct FunctionState {
    address: u32,
    file: String,
    start_line: u64,
    lines: u64,
    calls: u64,
    refs: u64,
    unimpl: u64,
}

pub(crate) fn parse_hex_u32(text: &str) -> Option<u32> {
    let trimmed = text
        .trim()
        .trim_start_matches("0x")
        .trim_start_matches("0X")
        .trim_end_matches(['u', 'U']);
    u32::from_str_radix(trimmed, 16).ok()
}

pub(crate) fn hex8(value: u32) -> String {
    format!("{value:08x}")
}

fn is_hex_digit(byte: u8) -> bool {
    byte.is_ascii_hexdigit()
}

/// Removes `/* ... */` comments and string literals from a C line. The lifted
/// C comments contain source VAs for every instruction; without stripping
/// them every instruction would look like a data xref.
fn strip_comments_and_strings(line: &str, in_comment: &mut bool) -> String {
    let bytes = line.as_bytes();
    let mut out = String::with_capacity(line.len());
    let mut index = 0;
    let mut in_string = false;
    let mut escaped = false;
    while index < bytes.len() {
        if *in_comment {
            if index + 1 < bytes.len() && bytes[index] == b'*' && bytes[index + 1] == b'/' {
                *in_comment = false;
                index += 2;
            } else {
                index += 1;
            }
            continue;
        }
        if in_string {
            if escaped {
                escaped = false;
                index += 1;
            } else if bytes[index] == b'\\' {
                escaped = true;
                index += 1;
            } else if bytes[index] == b'"' {
                in_string = false;
                out.push('"');
                index += 1;
            } else {
                out.push(' ');
                index += 1;
            }
            continue;
        }
        if index + 1 < bytes.len() && bytes[index] == b'/' && bytes[index + 1] == b'*' {
            *in_comment = true;
            index += 2;
            continue;
        }
        if index + 1 < bytes.len() && bytes[index] == b'/' && bytes[index + 1] == b'/' {
            break;
        }
        if bytes[index] == b'"' {
            in_string = true;
            out.push('"');
            index += 1;
            continue;
        }
        out.push(bytes[index] as char);
        index += 1;
    }
    out
}

/// Extracts `0x...` literal addresses >= 0x10000 from already stripped C.
fn extract_addresses(code: &str) -> Vec<u32> {
    let bytes = code.as_bytes();
    let mut out = Vec::new();
    let mut index = 0;
    while index + 2 < bytes.len() {
        if bytes[index] == b'0' && (bytes[index + 1] == b'x' || bytes[index + 1] == b'X') {
            let start = index + 2;
            let mut end = start;
            while end < bytes.len() && is_hex_digit(bytes[end]) && end - start < 8 {
                end += 1;
            }
            if end > start {
                let mut before = index;
                while before > 0 && bytes[before - 1].is_ascii_whitespace() {
                    before -= 1;
                }
                let is_offset =
                    before > 0 && (bytes[before - 1] == b'+' || bytes[before - 1] == b'-');
                if !is_offset {
                    let text = &code[start..end];
                    if let Ok(value) = u32::from_str_radix(text, 16) {
                        if value >= 0x0001_0000 {
                            out.push(value);
                        }
                    }
                }
                index = end;
                continue;
            }
        }
        index += 1;
    }
    out
}

/// Extracts `sub_XXXXXXXX` references from already stripped C.
fn extract_sub_refs(code: &str) -> Vec<u32> {
    let bytes = code.as_bytes();
    let mut out = Vec::new();
    let mut index = 0;
    while index + 12 <= bytes.len() {
        if &bytes[index..index + 4] == b"sub_" {
            let start = index + 4;
            let end = start + 8;
            if end <= bytes.len() && bytes[start..end].iter().all(|b| b.is_ascii_hexdigit()) {
                if let Ok(value) = u32::from_str_radix(&code[start..end], 16) {
                    if value >= 0x0001_0000 {
                        out.push(value);
                    }
                }
                index = end;
                continue;
            }
        }
        index += 1;
    }
    out
}

fn parse_unimpl(line: &str) -> Option<(u32, String)> {
    let marker = "RECOMP_UNIMPL(";
    let start = line.find(marker)? + marker.len();
    let rest = &line[start..];
    let comma = rest.find(',')?;
    let address = parse_hex_u32(rest[..comma].trim())?;
    let quote_start = rest[comma + 1..].find('"')? + comma + 1;
    let quote_end = rest[quote_start + 1..].find('"')? + quote_start + 1;
    Some((address, rest[quote_start + 1..quote_end].to_string()))
}

fn unimpl_reason(reason: &str) -> String {
    reason
        .split_whitespace()
        .next()
        .unwrap_or("unknown")
        .to_string()
}

fn parse_imports(path: &Path) -> io::Result<Vec<(u32, String)>> {
    if !path.exists() {
        return Ok(Vec::new());
    }
    let reader = BufReader::new(File::open(path)?);
    let mut imports = Vec::new();
    for line in reader.lines() {
        let line = line?;
        let trimmed = line.trim();
        if !trimmed.starts_with('{') {
            continue;
        }
        let Some(close) = trimmed.find('}') else {
            continue;
        };
        let inside = &trimmed[1..close];
        let Some((slot, name_part)) = inside.split_once(',') else {
            continue;
        };
        let Some(slot) = parse_hex_u32(slot) else {
            continue;
        };
        let name_start = match name_part.find('"') {
            Some(index) => index + 1,
            None => continue,
        };
        let name_end = match name_part[name_start..].find('"') {
            Some(index) => name_start + index,
            None => continue,
        };
        imports.push((slot, name_part[name_start..name_end].to_string()));
    }
    Ok(imports)
}

/// Builds the Forge index under `options.out_dir`.
pub fn build_index(options: &IndexOptions) -> io::Result<IndexSummary> {
    let lift_dir = &options.lift_dir;
    if !lift_dir.is_dir() {
        return Err(io::Error::new(
            io::ErrorKind::NotFound,
            format!("lift directory not found: {}", lift_dir.display()),
        ));
    }
    fs::create_dir_all(&options.out_dir)?;

    let mut source_files: Vec<PathBuf> = fs::read_dir(lift_dir)?
        .filter_map(|entry| entry.ok().map(|e| e.path()))
        .filter(|path| {
            path.file_name()
                .and_then(|name| name.to_str())
                .is_some_and(|name| {
                    name.starts_with("recomp_")
                        && name.ends_with(".c")
                        && name != "recomp_imports.c"
                        && name != "recomp_dispatch.c"
                })
        })
        .collect();
    source_files.sort();

    let xrefs_path = options.out_dir.join("xrefs.tsv");
    let symbols_path = options.out_dir.join("symbols.tsv");
    let unimpl_path = options.out_dir.join("unimplemented.tsv");
    let imports_path = options.out_dir.join("imports.tsv");

    let mut xrefs_writer = BufWriter::new(File::create(&xrefs_path)?);
    let mut symbols_writer = BufWriter::new(File::create(&symbols_path)?);
    let mut unimpl_writer = BufWriter::new(File::create(&unimpl_path)?);

    let mut summary = IndexSummary {
        files: source_files.len(),
        ..IndexSummary::default()
    };
    let mut largest: Vec<(u32, String, u64)> = Vec::new();
    let mut ref_counts: HashMap<u32, u64> = HashMap::new();
    let mut call_counts: HashMap<u32, u64> = HashMap::new();
    let mut reason_counts: BTreeMap<String, usize> = BTreeMap::new();

    for path in &source_files {
        let file_name = path
            .file_name()
            .and_then(|name| name.to_str())
            .unwrap_or("unknown")
            .to_string();
        let reader = BufReader::new(File::open(path)?);
        let mut current: Option<FunctionState> = None;
        let mut in_comment = false;
        let mut line_number: u64 = 0;

        let finalize = |state: FunctionState,
                        symbols_writer: &mut BufWriter<File>,
                        largest: &mut Vec<(u32, String, u64)>,
                        summary: &mut IndexSummary| {
            let _ = writeln!(
                symbols_writer,
                "{}\t{}\t{}\t{}\t{}\t{}\t{}\t{}",
                hex8(state.address),
                state.file,
                state.start_line,
                state.start_line + state.lines.saturating_sub(1),
                state.lines,
                state.calls,
                state.refs,
                state.unimpl
            );
            largest.push((state.address, state.file, state.lines));
            summary.lines += state.lines;
            summary.functions += 1;
            summary.calls += state.calls;
            summary.xrefs += state.refs;
            summary.unimplemented += state.unimpl as usize;
        };

        for line in reader.lines() {
            let line = line?;
            line_number += 1;
            let raw = line.as_str();

            let mut scan_line = raw;
            if raw.starts_with("void sub_") {
                if let Some(state) = current.take() {
                    finalize(state, &mut symbols_writer, &mut largest, &mut summary);
                }
                let address = raw
                    .strip_prefix("void sub_")
                    .and_then(|rest| rest.get(..8))
                    .and_then(parse_hex_u32);
                if let Some(address) = address {
                    current = Some(FunctionState {
                        address,
                        file: file_name.clone(),
                        start_line: line_number,
                        lines: 0,
                        calls: 0,
                        refs: 0,
                        unimpl: 0,
                    });
                }
                match raw.find('{') {
                    Some(brace) => scan_line = &raw[brace + 1..],
                    None => continue,
                }
            }

            let Some(state) = current.as_mut() else {
                continue;
            };
            state.lines += 1;

            let code = strip_comments_and_strings(scan_line, &mut in_comment);
            let has_unimpl = scan_line.contains("RECOMP_UNIMPL(");
            if let Some((site, reason)) = parse_unimpl(scan_line) {
                state.unimpl += 1;
                *reason_counts.entry(unimpl_reason(&reason)).or_insert(0) += 1;
                writeln!(
                    unimpl_writer,
                    "{}\t{}\t{}\t{}\t{}",
                    hex8(site),
                    reason,
                    hex8(state.address),
                    state.file,
                    line_number
                )?;
            }
            let function_refs = extract_sub_refs(&code);
            for target in function_refs {
                state.calls += 1;
                *call_counts.entry(target).or_insert(0) += 1;
                writeln!(
                    xrefs_writer,
                    "{}\tcall\t{}\t{}\t{}",
                    hex8(target),
                    hex8(state.address),
                    state.file,
                    line_number
                )?;
            }
            let addresses = if has_unimpl {
                Vec::new()
            } else {
                extract_addresses(&code)
            };
            for target in addresses {
                state.refs += 1;
                *ref_counts.entry(target).or_insert(0) += 1;
                writeln!(
                    xrefs_writer,
                    "{}\taddr\t{}\t{}\t{}",
                    hex8(target),
                    hex8(state.address),
                    state.file,
                    line_number
                )?;
            }
        }
        if let Some(state) = current.take() {
            finalize(state, &mut symbols_writer, &mut largest, &mut summary);
        }
    }

    xrefs_writer.flush()?;
    symbols_writer.flush()?;
    unimpl_writer.flush()?;

    let imports = parse_imports(&lift_dir.join("recomp_imports.c"))?;
    let mut imports_writer = BufWriter::new(File::create(&imports_path)?);
    let mut dll_counts: BTreeMap<String, usize> = BTreeMap::new();
    for (slot, name) in &imports {
        writeln!(imports_writer, "{}\t{}", hex8(*slot), name)?;
        let dll = name
            .split('!')
            .next()
            .unwrap_or("unknown")
            .to_ascii_lowercase();
        *dll_counts.entry(dll).or_insert(0) += 1;
    }
    imports_writer.flush()?;
    summary.imports = imports.len();
    summary.dll_counts = dll_counts.into_iter().collect();

    largest.sort_by(|a, b| b.2.cmp(&a.2).then(a.0.cmp(&b.0)));
    largest.truncate(20);
    summary.largest_functions = largest;

    let mut top_refs: Vec<(u32, u64)> = ref_counts
        .into_iter()
        .filter(|(address, _)| (0x0040_0000..0x0100_0000).contains(address))
        .collect();
    top_refs.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
    top_refs.truncate(20);
    summary.top_referenced = top_refs;

    let mut top_calls: Vec<(u32, u64)> = call_counts.into_iter().collect();
    top_calls.sort_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(&b.0)));
    top_calls.truncate(20);
    summary.top_called = top_calls;
    summary.unimpl_reasons = reason_counts.into_iter().collect();

    write_manifest(&options.out_dir.join("manifest.json"), options, &summary)?;
    write_report(&options.out_dir.join("report.txt"), options, &summary)?;
    Ok(summary)
}

fn write_manifest(path: &Path, options: &IndexOptions, summary: &IndexSummary) -> io::Result<()> {
    let mut out = BufWriter::new(File::create(path)?);
    writeln!(out, "{{")?;
    writeln!(
        out,
        "  \"project\": \"{}\",",
        escape_json(&options.project.display().to_string())
    )?;
    writeln!(
        out,
        "  \"lift_dir\": \"{}\",",
        escape_json(&options.lift_dir.display().to_string())
    )?;
    writeln!(out, "  \"files\": {},", summary.files)?;
    writeln!(out, "  \"functions\": {},", summary.functions)?;
    writeln!(out, "  \"lines\": {},", summary.lines)?;
    writeln!(out, "  \"xrefs\": {},", summary.xrefs)?;
    writeln!(out, "  \"calls\": {},", summary.calls)?;
    writeln!(out, "  \"imports\": {},", summary.imports)?;
    writeln!(out, "  \"unimplemented\": {},", summary.unimplemented)?;
    writeln!(out, "  \"dll_counts\": {{")?;
    for (index, (dll, count)) in summary.dll_counts.iter().enumerate() {
        let comma = if index + 1 == summary.dll_counts.len() {
            ""
        } else {
            ","
        };
        writeln!(out, "    \"{}\": {}{}", escape_json(dll), count, comma)?;
    }
    writeln!(out, "  }},")?;
    writeln!(out, "  \"unimplemented_reasons\": {{")?;
    for (index, (reason, count)) in summary.unimpl_reasons.iter().enumerate() {
        let comma = if index + 1 == summary.unimpl_reasons.len() {
            ""
        } else {
            ","
        };
        writeln!(out, "    \"{}\": {}{}", escape_json(reason), count, comma)?;
    }
    writeln!(out, "  }},")?;
    writeln!(out, "  \"top_referenced\": [")?;
    for (index, (address, count)) in summary.top_referenced.iter().enumerate() {
        let comma = if index + 1 == summary.top_referenced.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"address\": \"0x{}\", \"count\": {}}}{}",
            hex8(*address),
            count,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"top_called\": [")?;
    for (index, (address, count)) in summary.top_called.iter().enumerate() {
        let comma = if index + 1 == summary.top_called.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"address\": \"0x{}\", \"count\": {}}}{}",
            hex8(*address),
            count,
            comma
        )?;
    }
    writeln!(out, "  ],")?;
    writeln!(out, "  \"largest_functions\": [")?;
    for (index, (address, file, lines)) in summary.largest_functions.iter().enumerate() {
        let comma = if index + 1 == summary.largest_functions.len() {
            ""
        } else {
            ","
        };
        writeln!(
            out,
            "    {{\"address\": \"0x{}\", \"file\": \"{}\", \"lines\": {}}}{}",
            hex8(*address),
            escape_json(file),
            lines,
            comma
        )?;
    }
    writeln!(out, "  ]")?;
    writeln!(out, "}}")?;
    out.flush()
}

pub(crate) fn escape_json(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for ch in text.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if c < ' ' => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

fn write_report(path: &Path, options: &IndexOptions, summary: &IndexSummary) -> io::Result<()> {
    let mut out = BufWriter::new(File::create(path)?);
    writeln!(out, "haldx-forge index: {}", options.project.display())?;
    writeln!(out, "  lift: {}", options.lift_dir.display())?;
    writeln!(
        out,
        "  files={} functions={} lines={} xrefs={} calls={} imports={} unimplemented={}",
        summary.files,
        summary.functions,
        summary.lines,
        summary.xrefs,
        summary.calls,
        summary.imports,
        summary.unimplemented
    )?;
    if !summary.unimpl_reasons.is_empty() {
        writeln!(out, "  unimplemented reasons:")?;
        for (reason, count) in &summary.unimpl_reasons {
            writeln!(out, "    {reason}: {count}")?;
        }
    }
    if !summary.dll_counts.is_empty() {
        writeln!(out, "  imports by dll:")?;
        for (dll, count) in &summary.dll_counts {
            writeln!(out, "    {dll}: {count}")?;
        }
    }
    writeln!(out, "  top referenced addresses:")?;
    for (address, count) in &summary.top_referenced {
        writeln!(out, "    0x{} x{}", hex8(*address), count)?;
    }
    writeln!(out, "  top called functions:")?;
    for (address, count) in &summary.top_called {
        writeln!(out, "    0x{} x{}", hex8(*address), count)?;
    }
    writeln!(out, "  largest lifted functions:")?;
    for (address, file, lines) in &summary.largest_functions {
        writeln!(out, "    0x{} {} lines={}", hex8(*address), file, lines)?;
    }
    writeln!(
        out,
        "  tables: symbols.tsv xrefs.tsv unimplemented.tsv imports.tsv"
    )?;
    out.flush()
}

/// Formats an xref query against an existing index directory.
pub fn query_xrefs(index_dir: &Path, address: u32, limit: usize) -> io::Result<()> {
    let target = hex8(address);
    let path = index_dir.join("xrefs.tsv");
    let reader = BufReader::new(File::open(&path)?);
    let mut shown = 0;
    let mut total = 0;
    for line in reader.lines() {
        let line = line?;
        if line.starts_with(&target) && line.as_bytes().get(8) == Some(&b'\t') {
            total += 1;
            if shown < limit {
                println!("{line}");
                shown += 1;
            }
        }
    }
    eprintln!("xrefs 0x{target}: {total} match(es), showing {shown}");
    Ok(())
}

/// Looks up a function address in `symbols.tsv`.
pub fn query_function(index_dir: &Path, address: u32) -> io::Result<()> {
    let target = hex8(address);
    let path = index_dir.join("symbols.tsv");
    let reader = BufReader::new(File::open(&path)?);
    let mut found = false;
    for line in reader.lines() {
        let line = line?;
        if line.starts_with(&target) && line.as_bytes().get(8) == Some(&b'\t') {
            println!("address\tfile\tstart\tend\tlines\tcalls\trefs\tunimplemented");
            println!("0x{line}");
            found = true;
        }
    }
    if !found {
        eprintln!("func 0x{target}: not found in {}", path.display());
    }
    Ok(())
}

/// Prints the first `limit` unimplemented sites from the index.
pub fn query_unimplemented(index_dir: &Path, limit: usize) -> io::Result<()> {
    let path = index_dir.join("unimplemented.tsv");
    let reader = BufReader::new(File::open(&path)?);
    let mut total = 0;
    let mut shown = 0;
    for line in reader.lines() {
        let line = line?;
        total += 1;
        if shown < limit {
            println!("{line}");
            shown += 1;
        }
    }
    eprintln!("unimplemented: {total} site(s), showing {shown}");
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!(
            "haldx-forge-{}-{}-{}",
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
    fn indexes_symbols_xrefs_imports_and_unimplemented() {
        let project = temp_dir("project");
        let gen = project.join("gen");
        fs::create_dir_all(&gen).expect("gen dir");
        fs::write(
            gen.join("recomp_0000.c"),
            r#"void sub_00401000(void) {
    eax = MEM32(0x00863444u); /* 0x00401001: mov eax, dword ptr [0x863444] */
    RECOMP_CALL(sub_00402000);
}
void sub_00402000(void) { RECOMP_UNIMPL(0x00402005u, "3dnow pfadd mm0, mm1"); }
"#,
        )
        .expect("lift source");
        fs::write(
            gen.join("recomp_imports.c"),
            "const nfs_import_name_t nfs_import_names[] = {\n    { 0x00783000u, \"kernel32.dll!Sleep\" },\n};\n",
        )
        .expect("imports source");

        let options = IndexOptions::for_project(&project);
        let summary = build_index(&options).expect("index");
        assert_eq!(summary.files, 1);
        assert_eq!(summary.functions, 2);
        assert_eq!(summary.imports, 1);
        assert_eq!(summary.unimplemented, 1);
        assert_eq!(summary.calls, 1);
        assert_eq!(summary.xrefs, 1);

        let xrefs = fs::read_to_string(options.out_dir.join("xrefs.tsv")).expect("xrefs");
        assert!(xrefs.contains("863444\taddr\t00401000\trecomp_0000.c\t2"));
        assert!(xrefs.contains("00402000\tcall\t00401000\trecomp_0000.c\t3"));
        let unimpl = fs::read_to_string(options.out_dir.join("unimplemented.tsv")).expect("unimpl");
        assert!(unimpl.contains("00402005\t3dnow pfadd mm0, mm1\t00402000"));
        let imports = fs::read_to_string(options.out_dir.join("imports.tsv")).expect("imports");
        assert!(imports.contains("00783000\tkernel32.dll!Sleep"));
        fs::remove_dir_all(project).expect("cleanup");
    }

    #[test]
    fn strips_comments_before_scanning_addresses() {
        let mut in_comment = false;
        let code = strip_comments_and_strings(
            "    eax = MEM32(0x12345678u); /* 0x00401000: cmp eax, 0x00999999 */",
            &mut in_comment,
        );
        let addresses = extract_addresses(&code);
        assert_eq!(addresses, vec![0x1234_5678]);
        assert!(extract_addresses("MEM32(edi + 0x0085AD40)").is_empty());
    }
}
