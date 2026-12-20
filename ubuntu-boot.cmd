@echo off
setlocal
"C:\Users\legos\Documents\XSX\build\qemu\qemu-system-x86_64.exe" ^
  -name "Ubuntu / XSX-like 8c 16G + OSU1" ^
  -machine q35 -accel whpx -cpu max -smp 8,cores=8,threads=1 -m 16384 ^
  -drive "if=pflash,format=raw,readonly=on,file=C:\Users\legos\Documents\XSX\build\qemu\share\edk2-x86_64-code.fd" ^
  -drive "if=none,id=ssd,format=qcow2,file=C:\Users\legos\Documents\XSX\build\ubuntu-xsx.qcow2" ^
  -device nvme,drive=ssd,serial=XSXUBUNTU,bootindex=1 ^
  -drive "if=none,id=osu1,format=raw,readonly=on,file=C:\Users\legos\Documents\XSX\build\recovery.ntfs" ^
  -device nvme,drive=osu1,serial=XSXOSU1 ^
  -device virtio-vga -display sdl ^
  -nic user,model=virtio-net-pci,hostfwd=tcp::2222-:22
