// SPDX-License-Identifier: MIT
use std::fs;
use std::path::PathBuf;
use std::process::ExitCode;

use haldx_tools::forge::{
    build_index, query_function, query_unimplemented, query_xrefs, IndexOptions,
};
use haldx_tools::forge_audit::audit_project;
use haldx_tools::forge_fix::fix_project;

fn usage(program: &str) {
    eprintln!("usage: {program} <command> [options]");
    eprintln!();
    eprintln!("Commands:");
    eprintln!("  index [--project DIR] [--lift DIR] [--out DIR]");
    eprintln!("  audit [--project DIR] [--index DIR]");
    eprintln!("  report [--index DIR]");
    eprintln!("  xrefs <address> [--index DIR] [--limit N]");
    eprintln!("  func <address> [--index DIR]");
    eprintln!("  unimplemented [--index DIR] [--limit N]");
    eprintln!("  fix [--project DIR] [--index DIR] [--apply]");
}

fn parse_address(text: &str) -> Option<u32> {
    u32::from_str_radix(
        text.trim()
            .trim_start_matches("0x")
            .trim_start_matches("0X"),
        16,
    )
    .ok()
}

fn take_option(args: &[String], index: &mut usize, name: &str) -> Option<String> {
    if args.get(*index).map(String::as_str) != Some(name) {
        return None;
    }
    let value = args.get(*index + 1)?.clone();
    *index += 2;
    Some(value)
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().collect();
    let program = args
        .first()
        .cloned()
        .unwrap_or_else(|| "haldx-forge".into());
    let Some(command) = args.get(1).map(String::as_str) else {
        usage(&program);
        return ExitCode::from(2);
    };
    if matches!(command, "--help" | "-h" | "help") {
        usage(&program);
        return ExitCode::SUCCESS;
    }

    let mut project: Option<PathBuf> = None;
    let mut lift: Option<PathBuf> = None;
    let mut out: Option<PathBuf> = None;
    let mut index_dir: Option<PathBuf> = None;
    let mut limit: Option<usize> = None;
    let mut apply = false;
    let mut positional: Option<String> = None;

    let mut arg_index = 2;
    while arg_index < args.len() {
        if let Some(value) = take_option(&args, &mut arg_index, "--project") {
            project = Some(PathBuf::from(value));
        } else if let Some(value) = take_option(&args, &mut arg_index, "--lift") {
            lift = Some(PathBuf::from(value));
        } else if let Some(value) = take_option(&args, &mut arg_index, "--out") {
            out = Some(PathBuf::from(value));
        } else if let Some(value) = take_option(&args, &mut arg_index, "--index") {
            index_dir = Some(PathBuf::from(value));
        } else if let Some(value) = take_option(&args, &mut arg_index, "--limit") {
            match value.parse::<usize>() {
                Ok(parsed) => limit = Some(parsed),
                Err(_) => {
                    eprintln!("{program}: invalid --limit '{value}'");
                    return ExitCode::from(2);
                }
            }
        } else if args[arg_index] == "--apply" {
            apply = true;
            arg_index += 1;
        } else if args[arg_index].starts_with('-') {
            eprintln!("{program}: unknown option '{}'", args[arg_index]);
            usage(&program);
            return ExitCode::from(2);
        } else if positional.is_none() {
            positional = Some(args[arg_index].clone());
            arg_index += 1;
        } else {
            eprintln!("{program}: unexpected argument '{}'", args[arg_index]);
            usage(&program);
            return ExitCode::from(2);
        }
    }

    let result = match command {
        "index" => {
            let mut options =
                IndexOptions::for_project(project.unwrap_or_else(|| PathBuf::from(".")));
            if let Some(lift) = lift {
                options.lift_dir = lift;
            }
            if let Some(out) = out {
                options.out_dir = out;
            }
            match build_index(&options) {
                Ok(summary) => {
                    println!(
                        "indexed {} files, {} functions, {} lines, {} xrefs, {} calls, {} imports, {} unimplemented -> {}",
                        summary.files,
                        summary.functions,
                        summary.lines,
                        summary.xrefs,
                        summary.calls,
                        summary.imports,
                        summary.unimplemented,
                        options.out_dir.display()
                    );
                    audit_project(&options.project, &options.out_dir).map(|audit| {
                        println!(
                            "audit: unsupported={} sites/{} funcs, overrides={} expected/{} missing, traps={}, excluded={}, suspicious_boundaries={}, missing_imports={} -> {}/{{map.md,tasks.md,findings.json}}",
                            audit.unsupported_sites,
                            audit.unsupported_functions,
                            audit.expected_override_stubs,
                            audit.missing_overrides,
                            audit.trap_sites,
                            audit.excluded_sites,
                            audit.suspicious_boundaries,
                            audit.missing_imports,
                            options.out_dir.display()
                        );
                    })
                }
                Err(error) => Err(error),
            }
        }
        "audit" => {
            let project = project.unwrap_or_else(|| PathBuf::from("."));
            let index = index_dir.unwrap_or_else(|| project.join("work").join("forge"));
            audit_project(&project, &index).map(|audit| {
                println!(
                    "audit: unsupported={} sites/{} funcs, overrides={} expected/{} missing, traps={}, excluded={}, suspicious_boundaries={}, missing_imports={} -> {}",
                    audit.unsupported_sites,
                    audit.unsupported_functions,
                    audit.expected_override_stubs,
                    audit.missing_overrides,
                    audit.trap_sites,
                    audit.excluded_sites,
                    audit.suspicious_boundaries,
                    audit.missing_imports,
                    index.display()
                );
            })
        }
        "report" => {
            let index_dir = index_dir.unwrap_or_else(|| PathBuf::from("work/forge"));
            let path = index_dir.join("report.txt");
            fs::read_to_string(&path)
                .map(|text| print!("{text}"))
                .map_err(|error| {
                    std::io::Error::new(
                        error.kind(),
                        format!("cannot read {}: {error}", path.display()),
                    )
                })
        }
        "xrefs" => {
            let Some(address) = positional.as_deref().and_then(parse_address) else {
                eprintln!("{program}: xrefs requires a hex address");
                return ExitCode::from(2);
            };
            let index_dir = index_dir.unwrap_or_else(|| PathBuf::from("work/forge"));
            query_xrefs(&index_dir, address, limit.unwrap_or(200))
        }
        "func" => {
            let Some(address) = positional.as_deref().and_then(parse_address) else {
                eprintln!("{program}: func requires a hex address");
                return ExitCode::from(2);
            };
            let index_dir = index_dir.unwrap_or_else(|| PathBuf::from("work/forge"));
            query_function(&index_dir, address)
        }
        "unimplemented" => {
            let index_dir = index_dir.unwrap_or_else(|| PathBuf::from("work/forge"));
            query_unimplemented(&index_dir, limit.unwrap_or(100))
        }
        "fix" => {
            let project = project.unwrap_or_else(|| PathBuf::from("."));
            let index = index_dir.unwrap_or_else(|| project.join("work").join("forge"));
            fix_project(&project, &index, apply).map(|summary| {
                println!(
                    "fix: generated={} rules ({}), missing_imports {} -> {}, missing_overrides={}, unsupported_families={}, boundaries={} -> {}",
                    summary.generated_rules,
                    if summary.applied { "applied" } else { "dry-run" },
                    summary.missing_imports_before,
                    summary.missing_imports_after,
                    summary.missing_overrides,
                    summary.unsupported_families,
                    summary.suspicious_boundaries,
                    summary.output.display()
                );
            })
        }
        _ => {
            eprintln!("{program}: unknown command '{command}'");
            usage(&program);
            return ExitCode::from(2);
        }
    };

    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{program}: {error}");
            ExitCode::FAILURE
        }
    }
}
