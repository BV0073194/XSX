"""Export static firmware tables from a stopped, matching PC model. Run in WSL."""
import subprocess, struct, os, sys
cpus = 8 if "--smp8" in sys.argv else 1
os.environ['LD_LIBRARY_PATH']='q/usr/lib/x86_64-linux-gnu'
p=subprocess.Popen(f'q/usr/bin/qemu-system-x86_64 -L q/usr/share/qemu -bios q/usr/share/seabios/bios-256k.bin -S -machine pc -nodefaults -m 1536 -smp {cpus} -display none -qtest stdio -qtest-log /dev/null'.split(),stdin=-1,stdout=-1)
def read(key,n):
    p.stdin.write(f'outw 0x510 {key}\n'.encode())
    p.stdin.flush()
    assert p.stdout.readline().startswith(b'OK')
    data=bytearray()
    while n:
        k=min(n,256)
        p.stdin.write(b'inb 0x511\n'*k)
        p.stdin.flush()
        data.extend(int(p.stdout.readline().split()[1],16) for i in range(k))
        n-=k
    return data
try:
    # Configure the PIIX4 PM base before QEMU generates the FADT.
    for cmd in [b'outl 0xcf8 0x80000b40', b'outl 0xcfc 0x601', b'outl 0xcf8 0x80000b80', b'outb 0xcfc 1']:
        p.stdin.write(cmd+b'\n')
        p.stdin.flush()
        assert p.stdout.readline().startswith(b'OK')
    count=int.from_bytes(read(25,4),'big')
    assert count<256
    directory=read(25,4+64*count)
    files=[]
    for length,key,name in struct.iter_unpack('>IH2x56s',directory[4:]):
        name=name.rstrip(b'\0')
        print(name,length)
        if name in [b'etc/acpi/tables',b'etc/acpi/rsdp',b'etc/table-loader',b'etc/smbios/smbios-tables',b'etc/smbios/smbios-anchor',b'etc/e820']:
            files.append((name,read(key,length)))
    if len(files) != 6:
        raise RuntimeError('Missing firmware configuration files')
    with open('fw.bin','wb') as f:
        f.write(struct.pack('>I',len(files)))
        for i,(name,data) in enumerate(files):
            f.write(struct.pack('>IH2x56s',len(data),32+i,name))
        for name,data in files:
            f.write(data)
finally:
    p.terminate()
    p.wait()
