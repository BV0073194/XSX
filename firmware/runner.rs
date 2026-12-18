use std::{
    env, fs,
    process::{Command, Stdio},
    thread,
    time::{Duration, Instant},
};
fn main() {
    env::set_current_dir(env::current_exe().unwrap().parent().unwrap()).unwrap();
    let (test, recovery) = match env::args().nth(1).as_deref() {
        Some("test") => (true, false),
        Some("recovery-test") => (true, true),
        Some("recovery") => (false, true),
        None | Some("show") => (false, false),
        _ => panic!("usage: firmware [show|test|recovery|recovery-test]"),
    };
    // Place the split OVMF code at the reset vector. Use volatile variables.
    let code = fs::read("qemu/share/edk2-x86_64-code.fd").unwrap();
    assert!(code.len() <= 4 << 20, "Unexpected EDK2 image size");
    let mut rom = vec![0xff; (4 << 20) - code.len()];
    rom.extend(code);
    fs::write("efi-rom.fd", rom).unwrap();
    let mut q = Command::new("qemu/qemu-system-x86_64.exe");
    q.args([
        "-name",
        if recovery {
            "XSX-VM  /  Milestone 10  /  Xbox recovery diagnostics"
        } else {
            "XSX-VM  /  Milestone 8  /  UEFI recovery lab"
        },
        "-machine",
        "q35",
        "-accel",
        "tcg",
        "-smp",
        "8",
        "-m",
        "1024",
        "-nodefaults",
        "-display",
        if test { "none" } else { "sdl" },
        "-device",
        "VGA",
        "-monitor",
        if test { "stdio" } else { "none" },
        "-nic",
        "none",
        "-no-reboot",
        "-bios",
        "efi-rom.fd",
        "-drive",
        if recovery {
            "if=none,id=esp,format=raw,readonly=on,file=recovery-esp.img"
        } else {
            "if=none,id=esp,format=raw,readonly=on,file=xsx-esp.img"
        },
        "-device",
        "virtio-blk-pci,drive=esp,bootindex=1",
        "-drive",
        "if=none,id=recovery,format=raw,readonly=on,file=recovery.ntfs",
        "-device",
        "virtio-blk-pci,drive=recovery",
        "-chardev",
        if test {
            "file,id=trace,path=efi-test.log"
        } else {
            "file,id=trace,path=efi-guest.log"
        },
        "-device",
        "isa-debugcon,iobase=0x402,chardev=trace",
        "-device",
        "isa-debug-exit,iobase=0xf4,iosize=4",
    ]);
    if test {
        q.args(["-d", "int,cpu_reset", "-D", "efi-cpu.log"]);
    }
    let log = if test {
        "efi-test.log"
    } else {
        "efi-guest.log"
    };
    fs::write(log, "").unwrap();
    let mut p = q
        .stdin(if test { Stdio::piped() } else { Stdio::null() })
        .spawn()
        .unwrap();
    let now = Instant::now();
    let mut ready = false;
    let status = loop {
        if let Some(code) = p.try_wait().unwrap() {
            break code;
        }
        if !ready {
            ready = fs::read_to_string(log)
                .unwrap_or_default()
                .contains("XSX PASS");
        }
        if test && ready {
            use std::io::Write;
            p.stdin.take().unwrap().write_all(b"quit\n").unwrap();
            break p.wait().unwrap();
        }
        if !ready && now.elapsed() > Duration::from_secs(60) {
            let _ = p.kill();
            break p.wait().unwrap();
        }
        thread::sleep(Duration::from_millis(200));
    };
    let trace = fs::read_to_string(log).unwrap();
    println!(
        "{}",
        trace
            .lines()
            .rev()
            .take(20)
            .collect::<Vec<_>>()
            .into_iter()
            .rev()
            .collect::<Vec<_>>()
            .join("\n")
    );
    if (recovery && !trace.contains("M10 XVD headers read"))
        || !trace.contains("XSX PASS")
        || (!status.success() && (test || status.code() != Some(1)))
    {
        std::process::exit(1)
    }
}
