use std::{
    io::{self, Read, Write},
    path::Path,
};
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OdkIndex {
    Standard = 0,
    Green = 1,
    Red = 2,
}
#[link(name = "bcrypt")]
unsafe extern "system" {
    fn BCryptHash(
        alg: usize,
        secret: *const u8,
        secret_size: u32,
        data: *const u8,
        size: u32,
        out: *mut u8,
        len: u32,
    ) -> i32;
}
pub fn sha256(data: &[u8]) -> io::Result<[u8; 32]> {
    let mut hash = [0; 32];
    let n = u32::try_from(data.len()).map_err(|_| io::ErrorKind::InvalidInput)?;
    let rc = unsafe {
        BCryptHash(
            0x41,
            std::ptr::null(),
            0,
            data.as_ptr(),
            n,
            hash.as_mut_ptr(),
            32,
        )
    };
    if rc != 0 {
        return Err(io::Error::other("CNG SHA-256 failed"));
    }
    Ok(hash)
}
pub struct Key([u8; 32]);
impl Key {
    pub fn bytes(&self) -> &[u8; 32] {
        &self.0
    }
}
impl Drop for Key {
    fn drop(&mut self) {
        for b in &mut self.0 {
            unsafe { std::ptr::write_volatile(b, 0) }
        }
    }
}
pub trait KeyProvider {
    fn validated(&self, expected: &[u8; 32]) -> io::Result<Key>;
}
pub enum Source<'a> {
    File(&'a Path),
    Env(&'a str),
    Prompt,
}
fn parse(text: &str, expected: &[u8; 32]) -> io::Result<Key> {
    let s = text.trim();
    if s.len() != 64 || !s.is_ascii() {
        return Err(io::ErrorKind::InvalidData.into());
    }
    let mut k = Key([0; 32]);
    for (i, v) in k.0.iter_mut().enumerate() {
        *v =
            u8::from_str_radix(&s[2 * i..2 * i + 2], 16).map_err(|_| io::ErrorKind::InvalidData)?;
    }
    if sha256(&k.0)? != *expected {
        return Err(io::Error::new(
            io::ErrorKind::PermissionDenied,
            "SHA-256 mismatch; candidate rejected",
        ));
    }
    Ok(k)
}
impl KeyProvider for Source<'_> {
    fn validated(&self, expected: &[u8; 32]) -> io::Result<Key> {
        let mut s = String::new();
        match self {
            Source::File(p) => {
                std::fs::File::open(p)?.take(129).read_to_string(&mut s)?;
            }
            Source::Env(n) => s = std::env::var(n).map_err(|_| io::ErrorKind::NotFound)?,
            Source::Prompt => {
                eprint!("Lab key (visible input, 64 hex characters): ");
                io::stderr().flush()?;
                io::stdin().lock().take(129).read_line(&mut s)?;
            }
        }
        if s.len() > 128 {
            return Err(io::ErrorKind::InvalidData.into());
        }
        parse(&s, expected)
    }
}
use std::io::BufRead;
#[test]
fn known_answer() {
    let hash = [
        0x63, 0x0d, 0xcd, 0x29, 0x66, 0xc4, 0x33, 0x66, 0x91, 0x12, 0x54, 0x48, 0xbb, 0xb2, 0x5b,
        0x4f, 0xf4, 0x12, 0xa4, 0x9c, 0x73, 0x2d, 0xb2, 0xc8, 0xab, 0xc1, 0xb8, 0x58, 0x1b, 0xd7,
        0x10, 0xdd,
    ];
    let s = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    assert!(parse(s, &hash).is_ok());
    assert!(parse(s, &[0; 32]).is_err());
    assert!(parse("short", &hash).is_err());
}
