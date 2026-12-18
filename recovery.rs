// Windows host tool. Only create new files in a fresh working directory.
// No mount, volume handle, shell command, or physical device input.
use std::{
    env, fs,
    io::{self, Read},
    path::Path,
    process::Command,
};
const SOURCE: &str = "OSU1_ZipDrop/OSU1.zip";
const SHA: &str = "1ff5dcd43ccb90bfe2fce5c0944a8acc80cdb560a1b8a77f06ff9480237c7325";
const ZIP: &str = r"C:\Program Files\7-Zip\7z.exe";
fn run(tool: &str, args: &[&str]) -> io::Result<()> {
    if !Command::new(tool).args(args).status()?.success() {
        return Err(io::Error::other(format!("{tool} failed")));
    }
    Ok(())
}
fn linux(tool: &str, args: &[&str]) -> io::Result<()> {
    let executable = format!("../ntfs-tools/local/usr/{tool}");
    let mut command = vec![
        "-d",
        "Ubuntu",
        "--exec",
        "/usr/bin/env",
        "LD_LIBRARY_PATH=../ntfs-tools/local/usr/lib/x86_64-linux-gnu",
        &executable,
    ];
    command.extend_from_slice(args);
    run("wsl.exe", &command)
}
fn compare(a: &Path, b: &Path) -> io::Result<()> {
    let mut left = fs::File::open(a)?;
    let mut right = fs::File::open(b)?;
    if left.metadata()?.len() != right.metadata()?.len() {
        return Err(io::Error::other("size mismatch"));
    }
    let mut x = vec![0; 1 << 20];
    let mut y = vec![0; 1 << 20];
    loop {
        let n = left.read(&mut x)?;
        if n == 0 {
            break;
        }
        right.read_exact(&mut y[..n])?;
        if x[..n] != y[..n] {
            return Err(io::Error::other("payload mismatch"));
        }
    }
    Ok(())
}
fn main() -> io::Result<()> {
    let input = fs::OpenOptions::new()
        .read(true)
        .share_mode(1)
        .open(SOURCE)?;
    use std::os::windows::fs::OpenOptionsExt;
    let out = Command::new("cmake")
        .args(["-E", "sha256sum", SOURCE])
        .output()?;
    if !out.status.success()
        || String::from_utf8_lossy(&out.stdout)
            .split_whitespace()
            .next()
            != Some(SHA)
    {
        return Err(io::Error::other(
            "unrecognized archive, review before updating pin",
        ));
    }
    if Path::new("build/recovery.ntfs").try_exists()? {
        return Err(io::Error::other("output already exists"));
    }
    fs::create_dir("build/recovery-stage")?;
    env::set_current_dir("build/recovery-stage")?;
    run(ZIP, &["x", "-osource", "../../OSU1_ZipDrop/OSU1.zip"])?;
    drop(input);
    let raw = fs::File::create_new("media.img")?;
    raw.set_len(8 << 30)?;
    drop(raw);
    linux(
        "sbin/mkntfs",
        &[
            "-F",
            "-Q",
            "-s",
            "512",
            "-p",
            "0",
            "-H",
            "255",
            "-S",
            "63",
            "-L",
            "XSXUPDATE",
            "media.img",
        ],
    )?;
    linux(
        "bin/wimlib-imagex",
        &[
            "capture",
            "source",
            "stage.wim",
            "--compress=none",
            "--no-acls",
            "--quiet",
        ],
    )?;
    linux(
        "bin/wimlib-imagex",
        &[
            "apply",
            "stage.wim",
            "1",
            "media.img",
            "--no-acls",
            "--quiet",
        ],
    )?;
    fs::remove_file("stage.wim")?;
    run(
        ZIP,
        &["x", "-tNTFS", "-ocheck", "media.img", "$SystemUpdate/*"],
    )?;
    let mut files = Vec::new();
    for entry in fs::read_dir("source/$SystemUpdate")? {
        let item = entry?;
        let dest = Path::new("check/$SystemUpdate").join(item.file_name());
        if !item.file_type()?.is_file() {
            return Err(io::Error::other("unexpected source entry"));
        }
        compare(&item.path(), &dest)?;
        files.push((item.path(), dest));
    }
    if files.len() != 46 || fs::read_dir("check/$SystemUpdate")?.count() != 46 {
        return Err(io::Error::other("file count mismatch"));
    }
    fs::rename("media.img", "../recovery.ntfs")?;
    println!("Verified all 46 NTFS files byte-for-byte.");
    for (a, b) in files {
        fs::remove_file(a)?;
        fs::remove_file(b)?;
    }
    for dir in [
        "source/$SystemUpdate",
        "check/$SystemUpdate",
        "source",
        "check",
    ] {
        fs::remove_dir(dir)?;
    }
    env::set_current_dir("..")?;
    fs::remove_dir("recovery-stage")
}
