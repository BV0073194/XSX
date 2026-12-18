use std::{env,fs};
fn word(b:&mut[u8],i:usize,v:u16){b[i..i+2].copy_from_slice(&v.to_le_bytes())}
fn entry(b:&mut[u8],i:usize,name:&[u8;11],cluster:u16,size:u32){
 b[i..i+11].copy_from_slice(name);b[i+11]=if size==0{16}else{32};
 word(b,i+26,cluster);b[i+28..i+32].copy_from_slice(&size.to_le_bytes());
}
fn main(){
 let args:Vec<_>=env::args_os().collect();
 let app=fs::read(&args[1]).unwrap();
 assert!(app.starts_with(b"MZ") && app.len()<8<<20);
 let mut d=vec![0u8;16<<20];
 d[..11].copy_from_slice(b"\xeb\x3c\x90XSXVM   ");
 word(&mut d,11,512);d[13]=2;word(&mut d,14,1);d[16]=2;
 word(&mut d,17,512);word(&mut d,19,32768);d[21]=248;
 word(&mut d,22,64);word(&mut d,24,63);word(&mut d,26,255);d[36]=128;d[38]=41;
 d[39..62].copy_from_slice(b"XSX1XSX LAB    FAT16   ");
 word(&mut d,510,0xaa55);
 for fat in [512,65*512]{
   for i in 0..4{word(&mut d,fat+i*2,if i==0{0xfff8}else{0xffff});}
   let n=app.len().div_ceil(1024);
   for i in 0..n{word(&mut d,fat+2*(4+i),if i+1==n{65535}else{(5+i) as u16});}
 }
 let root=129*512;let efi=root+32*512;let boot=efi+1024;
 entry(&mut d,root,b"EFI        ",2,0);
 for (off,id,parent) in [(efi,2,0),(boot,3,2)]{
    entry(&mut d,off,b".          ",id,0);
    entry(&mut d,off+32,b"..         ",parent,0);
 }
 entry(&mut d,efi+64,b"BOOT       ",3,0);
 entry(&mut d,boot+64,b"BOOTX64 EFI",4,app.len() as u32);
 d[boot+1024..boot+1024+app.len()].copy_from_slice(&app);
 fs::write(&args[2],d).unwrap();
}
