//! Read-only Windows host inventory for XSX Workstation. No external crates.
use std::{ffi::c_void, io, mem::size_of, ptr};

#[repr(C)]
#[derive(Default)]
struct MemoryStatusEx {
    length: u32,
    load: u32,
    total_physical: u64,
    available_physical: u64,
    // Total/available page file, total/available virtual, available extended virtual.
    other: [u64; 5],
}

type Capability = unsafe extern "system" fn(u32, *mut i32, u32, *mut u32) -> i32;

#[link(name = "kernel32")]
unsafe extern "system" {
    fn GetActiveProcessorCount(group: u16) -> u32;
    fn GlobalMemoryStatusEx(info: *mut MemoryStatusEx) -> i32;
    fn LoadLibraryExW(name: *const u16, file: *mut c_void, flags: u32) -> *mut c_void;
    fn FreeLibrary(module: *mut c_void) -> i32;
    // Used only for WHvGetCapability, whose BOOL result uses a four-byte buffer.
    fn GetProcAddress(module: *mut c_void, name: *const u8) -> Option<Capability>;
}

fn whp_present() -> bool {
    const LOAD_LIBRARY_SEARCH_SYSTEM32: u32 = 0x800;
    const HYPERVISOR_PRESENT: u32 = 0;
    let dll: Vec<u16> = "WinHvPlatform.dll\0".encode_utf16().collect();
    // Keep the optional module loaded until the last call through its export.
    unsafe {
        let module = LoadLibraryExW(dll.as_ptr(), ptr::null_mut(), LOAD_LIBRARY_SEARCH_SYSTEM32);
        if module.is_null() {
            return false;
        }
        let mut present = 0;
        let mut written = 0;
        let size = size_of::<i32>() as u32;
        let ok = GetProcAddress(module, b"WHvGetCapability\0".as_ptr()).is_some_and(|query| {
            query(HYPERVISOR_PRESENT, &mut present, size, &mut written) >= 0
                && written == size && present != 0
        });
        FreeLibrary(module);
        ok
    }
}

fn main() -> io::Result<()> {
    const ALL_PROCESSOR_GROUPS: u16 = 0xffff;
    let mut memory = MemoryStatusEx {
        length: size_of::<MemoryStatusEx>() as u32,
        ..MemoryStatusEx::default()
    };
    let cpus = unsafe { GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) };
    if cpus == 0 || unsafe { GlobalMemoryStatusEx(&mut memory) } == 0 {
        return Err(io::Error::last_os_error());
    }
    println!(
        "{{\"logical_cpus\":{},\"total_mb\":{},\"available_mb\":{},\"whp\":{}}}",
        cpus, memory.total_physical >> 20, memory.available_physical >> 20, whp_present()
    );
    Ok(())
}
