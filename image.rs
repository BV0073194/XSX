use std::{env, fs, io::Write, process::Command};

#[derive(Default)]
struct Archive {
    bytes: Vec<u8>,
    ino: usize,
}
impl Archive {
    fn pad(&mut self, n: usize) {
        self.bytes.resize(self.bytes.len().next_multiple_of(n), 0);
    }
    fn add(&mut self, name: &str, mode: usize, data: &[u8]) {
        self.ino += 1;
        let (major, minor) = if name == "dev/console" {
            (5, 1)
        } else {
            (0, 0)
        };
        self.bytes.extend(b"070701");
        for v in [
            self.ino,
            mode,
            0,
            0,
            1,
            0,
            data.len(),
            0,
            0,
            major,
            minor,
            name.len() + 1,
            0,
        ] {
            assert!(v <= u32::MAX as usize);
            write!(self.bytes, "{v:08x}").unwrap();
        }
        self.bytes.extend(name.as_bytes());
        self.bytes.push(0);
        self.pad(4);
        self.bytes.extend(data);
        self.pad(4);
    }
    fn finish(mut self) -> Vec<u8> {
        self.add("TRAILER!!!", 0, &[]);
        self.pad(512);
        self.bytes
    }
}
fn digest(path: &str) -> String {
    let out = Command::new(env::args().nth(2).unwrap())
        .args(["-E", "sha256sum", path])
        .output()
        .unwrap();
    assert!(out.status.success());
    String::from_utf8(out.stdout)
        .unwrap()
        .split_whitespace()
        .next()
        .unwrap()
        .to_owned()
}
fn extract(archive: &str, member: &str) -> Vec<u8> {
    let out = Command::new("tar.exe")
        .args(["-xOf", archive, member])
        .output()
        .unwrap();
    assert!(out.status.success() && !out.stdout.is_empty(), "{member}");
    out.stdout
}
fn main() -> std::io::Result<()> {
    let mut a = Archive::default();
    match env::args().nth(1).unwrap().as_str() {
        "init" => {
            a.add("init", 0o100755, &fs::read("init.elf")?);
            let mut f = std::io::BufWriter::new(fs::File::create("init.inc")?);
            write!(f, "constexpr unsigned char initrd[]={{")?;
            for b in a.finish() {
                write!(f, "{b},")?;
            }
            writeln!(f, "}};")?;
            f.flush()?;
        }
        "shell" => {
            assert_eq!(
                digest("busybox.deb"),
                "70bc72272e4bd964482eda7414864ba307c0aabc703977d7c5a37f140e710d00"
            );
            fs::write("busybox.tar.xz", extract("busybox.deb", "data.tar.xz"))?;
            for d in ["dev", "proc", "sys", "tmp", "data", "bin", "etc"] {
                a.add(d, 0o40755, &[]);
            }
            a.add("dev/console", 0o20600, &[]);
            a.add(
                "bin/busybox",
                0o100755,
                &extract("busybox.tar.xz", "./usr/bin/busybox"),
            );
            a.add("bin/sh", 0o120777, b"busybox");
            a.add(
                "busybox-copyright",
                0o100644,
                &extract("busybox.tar.xz", "./usr/share/doc/busybox-static/copyright"),
            );
            a.add("init", 0o100755, &fs::read("shell_init.elf")?);
            a.add("bin/xsx-gpu", 0o100755, &fs::read("gpu_client.elf")?);
            a.add(
                "bin/xsx-dashboard",
                0o100755,
                &fs::read("dashboard_client.elf")?,
            );
            fs::write("shell.cpio", a.finish())?;
            fs::write(
                "shell.inc",
                format!("constexpr char shellHash[]=\"{}\";", digest("shell.cpio")),
            )?;
        }
        _ => panic!("expected init or shell"),
    }
    Ok(())
}
