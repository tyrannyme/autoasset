//! Stable identifiers.
//!
//! Every file's content is hashed with BLAKE3. An asset's ID is derived from the hash of its
//! primary file, so the same asset gets the same ID on any machine and in any folder, and copies
//! of it collapse into one entry. A pack's ID is derived from its root name and the relative
//! paths and sizes of its files, so a ZIP and its extracted folder are the same pack, and the ID
//! is known as soon as the folder has been listed.

use data_encoding::{Encoding, Specification};
use std::sync::LazyLock;

pub type Hash = [u8; 32];

static B32: LazyLock<Encoding> = LazyLock::new(|| {
    let mut spec = Specification::new();
    // Crockford-style alphabet, lowercase: no i, l, o, u.
    spec.symbols.push_str("0123456789abcdefghjkmnpqrstvwxyz");
    spec.encoding().expect("valid base32 spec")
});

/// 16 characters of base32 (80 bits) from the start of a hash.
pub fn short(hash: &[u8]) -> String {
    B32.encode(&hash[..10])
}

pub fn asset_id(primary: &Hash) -> String {
    let mut h = blake3::Hasher::new();
    h.update(b"autoasset/asset/v1\0");
    h.update(primary);
    short(h.finalize().as_bytes())
}

pub fn hex(hash: &[u8]) -> String {
    let mut s = String::with_capacity(hash.len() * 2);
    for b in hash {
        s.push_str(&format!("{b:02x}"));
    }
    s
}

pub fn from_hex(s: &str) -> Option<Hash> {
    if s.len() != 64 {
        return None;
    }
    let mut out = [0u8; 32];
    for (i, chunk) in s.as_bytes().chunks(2).enumerate() {
        let hi = (chunk[0] as char).to_digit(16)?;
        let lo = (chunk[1] as char).to_digit(16)?;
        out[i] = (hi * 16 + lo) as u8;
    }
    Some(out)
}

pub struct PackIdBuilder(blake3::Hasher);

impl PackIdBuilder {
    pub fn new(root_name: &str) -> Self {
        let mut h = blake3::Hasher::new();
        h.update(b"autoasset/pack/v1\0");
        h.update(root_name.to_lowercase().as_bytes());
        Self(h)
    }
    /// Call in sorted order of `rel`.
    pub fn file(&mut self, rel: &str, size: u64) {
        self.0.update(b"\0");
        self.0.update(rel.to_lowercase().as_bytes());
        self.0.update(&size.to_le_bytes());
    }
    pub fn finish(self) -> String {
        short(self.0.finalize().as_bytes())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ids_are_stable() {
        let h = *blake3::hash(b"hello").as_bytes();
        assert_eq!(asset_id(&h), asset_id(&h));
        assert_eq!(asset_id(&h).len(), 16);
        assert_eq!(from_hex(&hex(&h)), Some(h));
    }
}
