use ed25519_dalek::{Signer, SigningKey};
use std::{fs, io::Write};
fn main() {
    let mut seed = [0; 32];
    getrandom::getrandom(&mut seed).unwrap();
    let key = SigningKey::from_bytes(&seed);
    let mut image = fs::read("lab-kernel.efi").unwrap();
    let mut f = fs::File::create("signed.inc").unwrap();
    if std::env::args().nth(1).as_deref() == Some("m17") {
        let mut disk = vec![0u8; 4096];
        for (i, v) in [0x37585358u32, 1, image.len() as u32, 17].iter().enumerate() {
            disk[i*4..i*4+4].copy_from_slice(&v.to_le_bytes());
        }
        disk.extend(image);
        image = disk;
        getrandom::getrandom(&mut seed).unwrap();
        let root = SigningKey::from_bytes(&seed);
        let mut cert = b"XSX-LAB-17-AMD64".to_vec();
        cert.extend(key.verifying_key().as_bytes());
        for (name, data) in [
            ("root", root.verifying_key().as_bytes().as_slice()),
            ("cert", cert.as_slice()),
            ("proof", &root.sign(&cert).to_bytes()[..]),
        ] {
            write!(f, "static const unsigned char {name}[]={{").unwrap();
            for b in data { write!(f, "{b},").unwrap(); }
            writeln!(f, "}};").unwrap();
        }
    }
    let sig = key.sign(&image);
    key.verifying_key().verify_strict(&image, &sig).unwrap();
    for (name, data) in [
        ("anchor", key.verifying_key().as_bytes().as_slice()),
        ("signature", &sig.to_bytes()[..]),
        ("payload", &image[..]),
    ] {
        write!(f, "static const unsigned char {name}[]={{").unwrap();
        for b in data {
            write!(f, "{b},").unwrap();
        }
        writeln!(f, "}};").unwrap();
    }
    fs::write("lab-kernel.sig", sig.to_bytes()).unwrap();
    fs::write("lab-kernel.pub", key.verifying_key().as_bytes()).unwrap();
}
