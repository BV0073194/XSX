use std::{env,fs,process::{Command,Stdio},time::{Duration,Instant},thread};
fn main(){
 let dir=env::current_exe().unwrap().parent().unwrap().to_owned();
 env::set_current_dir(dir).unwrap();
 let stage=env::args().nth(1).unwrap_or("uefi".into());
 assert!(matches!(stage.as_str(),"uefi"|"nvme"|"usb"));
 let mut q=Command::new("qemu/qemu-system-x86_64.exe");
 q.args(["-machine","q35","-accel","whpx","-smp","8","-m","1024","-nodefaults","-display","none","-monitor","none","-nic","none","-no-reboot",
 "-bios","qemu/share/edk2-x86_64-code.fd",
 "-drive","if=none,id=esp,format=raw,readonly=on,file=xsx-esp.img","-device","virtio-blk-pci,drive=esp,bootindex=1",
 "-chardev","file,id=trace,path=efi-guest.log","-device","isa-debugcon,iobase=0x402,chardev=trace","-device","isa-debug-exit,iobase=0xf4,iosize=4"]);
 fs::write("efi-guest.log","").unwrap();
 let mut p=q.stdin(Stdio::null()).spawn().unwrap();
 let now=Instant::now();
 let status=loop{
    if let Some(code)=p.try_wait().unwrap(){break code}
    if now.elapsed()>Duration::from_secs(50){let _=p.kill();let _=p.wait();panic!("firmware watchdog expired")}
    thread::sleep(Duration::from_millis(50));
 };
 let trace=fs::read_to_string("efi-guest.log").unwrap();
 print!("{trace}");
 if status.code()!=Some(1)||!trace.contains("XSX PASS"){std::process::exit(1)}
}
