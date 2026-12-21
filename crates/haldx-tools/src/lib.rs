// SPDX-License-Identifier: MIT
//! Small, dependency-free helpers shared by the haldx host tools.
//!
//! `main.rs`/`haldx-cartridge-check` inspects cartridge binaries (container
//! format, size and FNV-1a fingerprint). `forge`/`haldx-forge` builds a local
//! static index over a project's lifted C so developers can query
//! functions, xrefs, imports and unimplemented sites without loading millions
//! of generated lines into context. The real console and HAL are C++ for now;
//! future Rust modules will attach through the same C ABI described in
//! `docs/ABI.md`.

pub mod forge;
pub mod forge_audit;
pub mod forge_fix;

use std::fs::File;
use std::io::{self, Read};
use std::path::{Path, PathBuf};

const FNV_OFFSET_BASIS: u64 = 0xcbf2_9ce4_8422_2325;
const FNV_PRIME: u64 = 0x0000_0100_0000_01b3;

/// Executable container detected from the leading bytes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BinaryFormat {
    Elf,
    Pe,
    MachO,
    Wasm,
    Unknown,
}

impl BinaryFormat {
    pub fn as_str(self) -> &'static str {
        match self {
            BinaryFormat::Elf => "elf",
            BinaryFormat::Pe => "pe",
            BinaryFormat::MachO => "macho",
            BinaryFormat::Wasm => "wasm",
            BinaryFormat::Unknown => "unknown",
        }
    }
}

/// Detects the container format from the first bytes of a file.
pub fn detect_format(bytes: &[u8]) -> BinaryFormat {
    if bytes.starts_with(b"\x7fELF") {
        return BinaryFormat::Elf;
    }
    if bytes.starts_with(b"\0asm") {
        return BinaryFormat::Wasm;
    }
    if bytes.len() >= 2 && &bytes[..2] == b"MZ" {
        return BinaryFormat::Pe;
    }
    const MACHO_MAGICS: [[u8; 4]; 5] = [
        [0xfe, 0xed, 0xfa, 0xce],
        [0xce, 0xfa, 0xed, 0xfe],
        [0xfe, 0xed, 0xfa, 0xcf],
        [0xcf, 0xfa, 0xed, 0xfe],
        [0xca, 0xfe, 0xba, 0xbe],
    ];
    if bytes.len() >= 4 && MACHO_MAGICS.iter().any(|magic| bytes[..4] == *magic) {
        return BinaryFormat::MachO;
    }
    BinaryFormat::Unknown
}

/// FNV-1a 64-bit fingerprint. Stable across runs and platforms.
pub fn fnv1a64(bytes: &[u8]) -> u64 {
    let mut hash = FNV_OFFSET_BASIS;
    for &byte in bytes {
        hash ^= u64::from(byte);
        hash = hash.wrapping_mul(FNV_PRIME);
    }
    hash
}

#[derive(Debug, Clone)]
pub struct BinaryInfo {
    pub path: PathBuf,
    pub size: u64,
    pub format: BinaryFormat,
    pub fnv1a64: u64,
}

/// Reads a file once, streaming the hash and keeping only the magic prefix.
pub fn inspect(path: &Path) -> io::Result<BinaryInfo> {
    let mut file = File::open(path)?;
    let size = file.metadata()?.len();

    let mut prefix = Vec::with_capacity(16);
    let mut buffer = [0u8; 64 * 1024];
    let mut hash = FNV_OFFSET_BASIS;

    loop {
        let read = file.read(&mut buffer)?;
        if read == 0 {
            break;
        }
        let chunk = &buffer[..read];
        for &byte in chunk {
            hash ^= u64::from(byte);
            hash = hash.wrapping_mul(FNV_PRIME);
        }
        if prefix.len() < 16 {
            let take = (16 - prefix.len()).min(chunk.len());
            prefix.extend_from_slice(&chunk[..take]);
        }
    }

    Ok(BinaryInfo {
        path: path.to_path_buf(),
        size,
        format: detect_format(&prefix),
        fnv1a64: hash,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fnv_vectors() {
        assert_eq!(fnv1a64(b""), 0xcbf2_9ce4_8422_2325);
        assert_eq!(fnv1a64(b"hello"), 0xa430_d846_80aa_bd0b);
    }

    #[test]
    fn formats() {
        assert_eq!(detect_format(b"\x7fELF\x02\x01"), BinaryFormat::Elf);
        assert_eq!(detect_format(b"MZ\x90\x00"), BinaryFormat::Pe);
        assert_eq!(detect_format(b"\0asm\x01\x00\x00\x00"), BinaryFormat::Wasm);
        assert_eq!(
            detect_format(&[0xfe, 0xed, 0xfa, 0xce]),
            BinaryFormat::MachO
        );
        assert_eq!(detect_format(b"not a binary"), BinaryFormat::Unknown);
    }
}
