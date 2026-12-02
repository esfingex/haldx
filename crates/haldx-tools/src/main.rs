// SPDX-License-Identifier: MIT
use std::path::PathBuf;
use std::process::ExitCode;

use haldx_tools::inspect;

fn usage(program: &str) {
    eprintln!("usage: {program} [--json] <cartridge-path>");
    eprintln!();
    eprintln!("Inspects a haldx cartridge shared library: container format, size and");
    eprintln!("FNV-1a 64 fingerprint. It does not execute the cartridge.");
}

fn json_escape(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for ch in text.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

fn main() -> ExitCode {
    let mut json = false;
    let mut path: Option<PathBuf> = None;

    let args: Vec<String> = std::env::args().collect();
    let program = args
        .first()
        .cloned()
        .unwrap_or_else(|| "haldx-cartridge-check".into());

    for arg in &args[1..] {
        match arg.as_str() {
            "--json" => json = true,
            "--help" | "-h" => {
                usage(&program);
                return ExitCode::SUCCESS;
            }
            other if other.starts_with('-') => {
                eprintln!("{program}: unknown option '{other}'");
                usage(&program);
                return ExitCode::from(2);
            }
            other => {
                if path.is_some() {
                    eprintln!("{program}: only one path is accepted");
                    usage(&program);
                    return ExitCode::from(2);
                }
                path = Some(PathBuf::from(other));
            }
        }
    }

    let Some(path) = path else {
        usage(&program);
        return ExitCode::from(2);
    };

    match inspect(&path) {
        Ok(info) => {
            if json {
                println!(
                    "{{\"path\":\"{}\",\"format\":\"{}\",\"size\":{},\"fnv1a64\":\"0x{:016x}\"}}",
                    json_escape(&info.path.display().to_string()),
                    info.format.as_str(),
                    info.size,
                    info.fnv1a64
                );
            } else {
                println!("path: {}", info.path.display());
                println!("format: {}", info.format.as_str());
                println!("size: {} bytes", info.size);
                println!("fnv1a64: 0x{:016x}", info.fnv1a64);
            }
            ExitCode::SUCCESS
        }
        Err(error) => {
            eprintln!("{program}: {}: {error}", path.display());
            ExitCode::FAILURE
        }
    }
}
