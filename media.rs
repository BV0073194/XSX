#![cfg_attr(not(test), no_std)]

fn scan(data: &[u8]) -> u32 {
    let mut flags = 0;
    let mut udf = 0;
    for sector in data.chunks_exact(2048).take(32) {
        if sector[6] != 1 {
            continue;
        }
        match &sector[1..6] {
            b"CD001" if sector[0] == 1 && sector[128..132] == [0, 8, 8, 0] => flags |= 1,
            b"CD001" if sector[0] == 0 && &sector[7..30] == b"EL TORITO SPECIFICATION" => {
                flags |= 4
            }
            b"BEA01" => udf = 1,
            b"NSR02" | b"NSR03" if udf == 1 => udf = 2,
            b"TEA01" if udf == 2 => flags |= 2,
            _ => {}
        }
    }
    flags
}

/// # Safety
/// The caller keeps len readable, initialized bytes alive for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_scan(ptr: *const u8, len: usize) -> u32 {
    if ptr.is_null() || len > 65536 || len % 2048 != 0 {
        return 0;
    }
    scan(unsafe { core::slice::from_raw_parts(ptr, len) })
}

#[test]
fn udf_sequence() {
    let mut data = [0; 6144];
    for (s, tag) in data
        .chunks_exact_mut(2048)
        .zip([b"BEA01", b"NSR03", b"TEA01"])
    {
        s[1..6].copy_from_slice(tag);
        s[6] = 1;
    }
    assert_eq!(scan(&data), 2);
    assert_eq!(scan(&data[2048..]), 0);
    assert_eq!(scan(&data[..6143]), 0);
}
#[test]
fn iso_and_bounds() {
    let mut data = [0; 2048];
    data[..7].copy_from_slice(b"\x01CD001\x01");
    assert_eq!(scan(&data), 0);
    data[128..132].copy_from_slice(&[0, 8, 8, 0]);
    assert_eq!(scan(&data), 1);
    unsafe {
        assert_eq!(xsx_scan(data.as_ptr(), 2047), 0);
        assert_eq!(xsx_scan(core::ptr::null(), 2048), 0);
    }
}

// Resolve only data accesses inside the research RAM aperture above PCI MMIO.
#[unsafe(no_mangle)]
pub extern "C" fn xsx_ram_offset(gpa: u64, access: u32) -> u64 {
    const BASE: u64 = 1 << 32;
    let offset = gpa.wrapping_sub(BASE);
    if access > 1 || offset >= 16 << 30 {
        return u64::MAX;
    }
    offset & !4095
}

#[test]
fn ram_bounds() {
    let base = 1u64 << 32;
    let end = base + (16 << 30);
    for bad in [0, base - 1, end, u64::MAX] {
        assert_eq!(xsx_ram_offset(bad, 0), u64::MAX);
    }
    assert_eq!(xsx_ram_offset(base, 0), 0);
    assert_eq!(xsx_ram_offset(end - 1, 1), (16 << 30) - 4096);
    assert_eq!(xsx_ram_offset(base, 2), u64::MAX);
    assert_eq!(xsx_ram_offset(base, 3), u64::MAX);
}

// Inspect only a single-volume ZIP directory contained in the last 64 KiB.
// No extraction, decompression, decryption or filesystem path construction.
fn number<const N: usize>(b: &[u8], offset: usize) -> Option<u64> {
    let mut value = 0;
    for (i, &v) in b.get(offset..offset.checked_add(N)?)?.iter().enumerate() {
        value |= (v as u64) << (8 * i);
    }
    Some(value)
}

fn update_index(tail: &[u8], length: u64) -> Option<u64> {
    let base = length.checked_sub(tail.len() as u64)?;
    let end = tail.len().checked_sub(22)?;
    let e = tail.get(end..)?;
    if !e.starts_with(b"PK\x05\x06")
        || number::<4>(e, 4)? != 0
        || number::<2>(e, 20)? != 0
        || number::<2>(e, 8)? != number::<2>(e, 10)?
    {
        return None;
    }
    let mut count = number::<2>(e, 10)?;
    let mut size = number::<4>(e, 12)?;
    let mut start = number::<4>(e, 16)?;
    let mut stop = end;
    if start == 0xffff_ffff || size == 0xffff_ffff || count == 65535 {
        let loc = tail.get(end.checked_sub(20)?..end)?;
        if !loc.starts_with(b"PK\x06\x07")
            || number::<4>(loc, 4)? != 0
            || number::<4>(loc, 16)? != 1
        {
            return None;
        }
        stop = end.checked_sub(76)?;
        if number::<8>(loc, 8)? != base + stop as u64 {
            return None;
        }
        let z = tail.get(stop..)?;
        if !z.starts_with(b"PK\x06\x06")
            || number::<8>(z, 4)? != 44
            || number::<8>(z, 16)? != 0
            || number::<8>(z, 24)? != number::<8>(z, 32)?
        {
            return None;
        }
        count = number::<8>(z, 32)?;
        size = number::<8>(z, 40)?;
        start = number::<8>(z, 48)?;
    }
    if count == 0 || count > 512 || start.checked_add(size)? != base + stop as u64 {
        return None;
    }
    let mut dir = tail.get(start.checked_sub(base)? as usize..stop)?;
    let mut mask = 0u64;
    let mut xvds = 0u64;
    for _ in 0..count {
        if !dir.starts_with(b"PK\x01\x02") || number::<2>(dir, 34)? != 0 {
            return None;
        }
        let n = 46 + number::<2>(dir, 28)? as usize;
        let name = dir.get(46..n)?.strip_prefix(b"$SystemUpdate/")?;
        if !name
            .iter()
            .all(|c| c.is_ascii_alphanumeric() || matches!(c, b'-' | b'_' | b'.'))
            || name == b".."
            || name == b"."
        {
            return None;
        }
        if name.ends_with(b".xvd") {
            xvds += 1;
        }
        let bit = match name {
            b"ScarlettHost.xvd" => 1,
            b"system.xvd" => 2,
            b"updater.xvd" => 4,
            b"host.xvd" => 8,
            b"nvmefw.xvd" => 16,
            _ => 0,
        };
        if mask & bit != 0 {
            return None;
        }
        mask |= bit;
        dir = dir.get(n + number::<2>(dir, 30)? as usize + number::<2>(dir, 32)? as usize..)?;
    }
    if !dir.is_empty() || mask & 7 != 7 {
        return None;
    }
    Some(count << 32 | xvds << 16 | mask)
}

/// # Safety
/// Caller supplies len readable bytes for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_update_index(ptr: *const u8, len: usize, length: u64) -> u64 {
    if ptr.is_null() || len > 65536 {
        return 0;
    }
    update_index(unsafe { core::slice::from_raw_parts(ptr, len) }, length).unwrap_or(0)
}

#[test]
fn official_directory_layout() {
    let mut buf = Vec::new();
    for name in ["ScarlettHost.xvd", "system.xvd", "updater.xvd"] {
        let full = format!("$SystemUpdate/{name}");
        let mut h = [0u8; 46];
        h[..4].copy_from_slice(b"PK\x01\x02");
        h[28] = full.len() as u8;
        buf.extend(h);
        buf.extend(full.as_bytes());
    }
    let mut end = [0u8; 22];
    end[..4].copy_from_slice(b"PK\x05\x06");
    end[8] = 3;
    end[10] = 3;
    end[12..16].copy_from_slice(&(buf.len() as u32).to_le_bytes());
    buf.extend(end);
    let size = buf.len() as u64;
    assert_eq!(update_index(&buf, size), Some(3 << 32 | 3 << 16 | 7));
    for i in 0..buf.len() {
        assert_eq!(update_index(&buf[..i], i as u64), None);
    }
    buf[60] = b'/';
    assert_eq!(update_index(&buf, size), None);
}

// Check the geometry produced by recovery.rs before presenting the volume.
fn ntfs_geometry(b: &[u8], length: u64) -> bool {
    b.len() == 512
        && b.get(3..11) == Some(b"NTFS    ")
        && b.get(510..) == Some(&[0x55, 0xaa])
        && number::<2>(b, 11) == Some(512)
        && b[13] == 8
        && length >= 8192
        && length % 4096 == 0
        && number::<8>(b, 40) == Some(length / 512 - 1)
        && [48, 56]
            .iter()
            .all(|&i| number::<8>(b, i).is_some_and(|lcn| lcn != 0 && lcn < length / 4096))
}
/// # Safety
/// Both pointers must refer to readable, initialized 512-byte sectors.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_recovery_geometry(
    first: *const u8,
    last: *const u8,
    length: u64,
) -> u32 {
    if first.is_null() || last.is_null() {
        return 0;
    }
    let boot = unsafe { core::slice::from_raw_parts(first, 512) };
    let backup = unsafe { core::slice::from_raw_parts(last, 512) };
    (ntfs_geometry(boot, length) && boot == backup) as u32
}
#[test]
fn recovery_bounds() {
    let mut b = [0u8; 512];
    b[3..11].copy_from_slice(b"NTFS    ");
    b[510..].copy_from_slice(&[0x55, 0xaa]);
    b[12] = 2;
    b[13] = 8;
    b[40] = 31;
    b[48] = 1;
    b[56] = 2;
    assert!(ntfs_geometry(&b, 16384));
    assert!(!ntfs_geometry(&b, 16383));
    assert!(!ntfs_geometry(&b, 8192));
    let old = b;
    b[48] = 4;
    assert!(!ntfs_geometry(&b, 16384));
    assert_eq!(
        unsafe { xsx_recovery_geometry(old.as_ptr(), b.as_ptr(), 16384) },
        0
    );
}

// Optional integration test launched by CTest. Never alter the real volume.
#[test]
fn startup_faults() {
    let Some(exe) = std::env::var_os("XSX_STARTUP_EXE") else {
        return;
    };
    let path = std::env::temp_dir().join(format!("xsx-startup-{}.img", std::process::id()));
    use std::io::Write;

    let mut buf = [0u8; 16384];
    buf[3..11].copy_from_slice(b"NTFS    ");
    buf[510..512].copy_from_slice(&[0x55, 0xaa]);
    buf[12] = 2;
    buf[13] = 8;
    buf[40] = 31;
    buf[48] = 1;
    buf[56] = 2;
    buf[64] = 246;
    let check = |data: &[u8], code: i32, text: &str| {
        let mut f = std::fs::File::create_new(&path).unwrap();
        f.write_all(data).unwrap();
        drop(f);
        let out = std::process::Command::new(&exe)
            .args(["--xbox", "--startup"])
            .arg(&path)
            .output()
            .unwrap();
        std::fs::remove_file(&path).unwrap();
        let errors = String::from_utf8_lossy(&out.stderr);
        assert_eq!(out.status.code(), Some(code), "{errors}");
        assert!(errors.contains(text), "{errors}");
    };
    check(&buf, 3, "backup sector");
    buf.copy_within(0..512, 16384 - 512);
    buf[4096 + 22] = 1;
    check(&buf, 4, "invalid MFT record");
    buf[4096 + 22] = 0;
    check(&buf, 4, "unsupported data runs");
}
// Read-only validation of the v3 dynamic, encrypted OSU1 profile.
// Layout reference: https://github.com/emoose/xvdtool/tree/master/LibXboxOne/XVD
const PAGE: usize = 4096;
const FAN: usize = 170;
type Hasher = unsafe extern "C" fn(*const u8, *mut u8) -> i32;

fn verify_pages(image: &[u8], sha: Hasher, selected: Option<usize>) -> Result<u32, u32> {
    if image.len() < 4 * PAGE || image.len() % PAGE != 0 || image.len() > 2usize << 30 {
        return Err(1);
    }
    let h = &image[512..PAGE];
    if !h.starts_with(b"msft-xvd")
        || number::<4>(h, 12) != Some(3)
        || number::<4>(h, 8) != Some(1)
        || number::<4>(h, 128) != Some(1)
        || number::<4>(h, 136) != Some(0)
        || h[0x270] != 0
        || number::<4>(h, 152) != Some(170 * 4096)
    {
        return Err(2);
    }
    let drive = number::<8>(h, 24).ok_or(2u32)?;
    if drive == 0 || drive > 1 << 34 {
        return Err(3);
    }
    let mut pages = (drive as usize).div_ceil(PAGE);
    for off in [140, 144, 148] {
        pages += (number::<4>(h, off).ok_or(2u32)? as usize).div_ceil(PAGE);
    }
    // Directory levels run from the root down to the data hashes.
    let leaves = pages.div_ceil(FAN);
    let parents = leaves.div_ceil(FAN);
    if parents > FAN {
        return Err(3);
    }
    let first_leaf = 3 + if leaves > 1 { 1 } else { 0 } + if parents > 1 { parents } else { 0 };
    let first_data = first_leaf + leaves;
    let total = image.len() / PAGE;
    if total <= first_data || total - first_data > pages {
        return Err(3);
    }
    let mut digest = [0u8; 32];
    // A single-page request follows child -> parent until reaching the root.
    // Full scans visit each node just once in storage order.
    let mut pos = selected.unwrap_or(3);
    if selected.is_some() && (pos < first_data || pos >= total) {
        return Err(8);
    }
    while pos < total {
        let p = image.get(pos * PAGE..(pos + 1) * PAGE).ok_or(3u32)?;
        if unsafe { sha(p.as_ptr(), digest.as_mut_ptr()) } != 1 {
            return Err(4);
        }
        if pos == 3 {
            if digest != h[64..96] {
                return Err(5);
            }
            if selected.is_some() {
                break;
            }
            pos += 1;
            continue;
        }
        let (parent, index) = if pos >= first_data {
            (first_leaf, pos - first_data)
        } else if pos >= first_leaf {
            (if parents > 1 { 4 } else { 3 }, pos - first_leaf)
        } else {
            (3, pos - 4)
        };
        let entry = (parent + index / FAN) * PAGE + (index % FAN) * 24;
        // Encrypted data entries use the last four bytes for metadata.
        let width = if pos >= first_data { 20 } else { 24 };
        if image.get(entry..entry + width) != Some(&digest[..width]) {
            return Err(if pos >= first_data { 7 } else { 6 });
        }
        pos = if selected.is_some() {
            parent + index / FAN
        } else {
            pos + 1
        };
    }
    Ok((total - first_data) as u32)
}

fn verify_tree(image: &[u8], sha: Hasher) -> Result<u32, u32> {
    verify_pages(image, sha, None)
}

/// # Safety
/// Caller supplies immutable image bytes and a callback that reads a
/// 4096-byte page and writes the 32-byte digest. No pointer may be retained.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_xvd_read_fault(
    ptr: *const u8,
    len: usize,
    sha: Hasher,
    offset: usize,
    access: u32,
) -> u32 {
    if ptr.is_null() || len > 2usize << 30 || offset >= len || access != 0 {
        return 8;
    }
    let image = unsafe { core::slice::from_raw_parts(ptr, len) };
    verify_pages(image, sha, Some(offset / PAGE))
        .err()
        .unwrap_or(0)
}
/// # Safety
/// The image must remain readable for len bytes. The callback must read
/// exactly 4096 bytes and write 32 digest bytes without retaining pointers.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_xvd_tree(
    ptr: *const u8,
    len: usize,
    sha: Hasher,
    verified: *mut u32,
) -> u32 {
    if ptr.is_null() || verified.is_null() || len > 2usize << 30 {
        return 1;
    }
    unsafe { *verified = 0 };
    match verify_tree(unsafe { core::slice::from_raw_parts(ptr, len) }, sha) {
        Ok(n) => {
            unsafe { *verified = n };
            0
        }
        Err(e) => e,
    }
}

#[test]
fn xvd_corruption() {
    // Toy checksum isolates the parser and tree indexing from the host SHA provider.
    unsafe extern "C" fn checksum(p: *const u8, out: *mut u8) -> i32 {
        let data = unsafe { core::slice::from_raw_parts(p, PAGE) };
        unsafe { out.write_bytes(data.iter().fold(0u8, |x, &b| x ^ b), 32) };
        1
    }
    let mut b = vec![0u8; 7 * PAGE];
    b[512..520].copy_from_slice(b"msft-xvd");
    b[520] = 1;
    b[524] = 3;
    b[640] = 1;
    b[536..544].copy_from_slice(&(171u64 * 4096).to_le_bytes());
    b[664..668].copy_from_slice(&(170u32 * 4096).to_le_bytes());
    assert_eq!(verify_tree(&b, checksum), Ok(1));
    let fault = |img: &[u8], offset, kind| unsafe {
        xsx_xvd_read_fault(img.as_ptr(), img.len(), checksum, offset, kind)
    };
    assert_eq!(fault(&b, b.len() - 1, 0), 0);
    for pos in [0, 3 * PAGE, 6 * PAGE - 1, b.len(), usize::MAX] {
        assert_eq!(fault(&b, pos, 0), 8);
    }
    for kind in [1, 2, 3] {
        assert_eq!(fault(&b, 6 * PAGE, kind), 8);
    }
    for (offset, code) in [
        (512, 2),
        (576, 5),
        (3 * PAGE, 5),
        (4 * PAGE, 6),
        (6 * PAGE, 7),
    ] {
        b[offset] ^= 1;
        assert_eq!(verify_tree(&b, checksum), Err(code));
        // A bottom-up walk detects a corrupted parent entry at its child first.
        let expected = if offset == 3 * PAGE {
            6
        } else if offset == 4 * PAGE {
            7
        } else {
            code
        };
        assert_eq!(fault(&b, 6 * PAGE, 0), expected);
        b[offset] ^= 1;
    }
    assert_eq!(verify_tree(&b[..6 * PAGE], checksum), Err(3));
}

// Page-granular ranges for the immutable handoff. Reject partial pages
// instead of exposing padding or bytes belonging to the following slot.
#[unsafe(no_mangle)]
pub extern "C" fn xsx_sealed_range(offset: u64, length: u64, next: u64, capacity: u64) -> u32 {
    u32::from(
        offset >= 65536
            && length != 0
            && next <= capacity
            && (offset | length | next | capacity) & 4095 == 0
            && offset.checked_add(length).is_some_and(|end| end <= next),
    )
}

#[test]
fn sealed_range_boundaries() {
    let valid = |a, n, b| xsx_sealed_range(a, n, b, 1792 << 20) == 1;
    assert!(valid(65536, 115306496, 128 << 20));
    assert!(valid(128 << 20, 75051008, 224 << 20));
    assert!(valid(224 << 20, 1599512576, 1792 << 20));
    assert!(!valid(0, 4096, 65536));
    assert!(!valid(65536, 0, 128 << 20));
    assert!(!valid(65536, 4097, 128 << 20));
    assert!(!valid(65536, 128 << 20, 128 << 20));
    assert!(!valid(u64::MAX - 4095, 4096, 128 << 20));
    assert!(!valid(65536, 4096, 2048 << 20));
}

// One complete 4 KiB XTS data unit. AES operations are supplied by Windows CNG.
// No partial blocks or ciphertext stealing. Tweak input is already AES encrypted.
fn masks(page: &mut [u8], mut t: u128) {
    for block in page.chunks_exact_mut(16) {
        for (byte, mask) in block.iter_mut().zip(t.to_le_bytes()) {
            *byte ^= mask;
        }
        let carry = 0u128.wrapping_sub(t >> 127);
        t = (t << 1) ^ (carry & 0x87);
    }
}

/// # Safety
/// page points to 4096 writable bytes and seed to 16 disjoint readable bytes.
/// Neither buffer may be accessed concurrently.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn xsx_xts_masks(page: *mut u8, len: usize, seed: *const u8) -> u32 {
    if page.is_null() || seed.is_null() || len != 4096 {
        return 0;
    }
    let t = unsafe { core::ptr::read_unaligned(seed.cast::<[u8; 16]>()) };
    masks(
        unsafe { core::slice::from_raw_parts_mut(page, len) },
        u128::from_le_bytes(t),
    );
    1
}

#[test]
fn xts_block_order() {
    let mut page = [0u8; 4096];
    masks(&mut page, 1 << 127);
    assert_eq!(page[15], 128);
    assert_eq!(page[16], 0x87);
    assert_eq!(&page[32..34], &[14, 1]);
    masks(&mut page, 1 << 127);
    assert!(page.iter().all(|&b| b == 0));
    assert_eq!(
        unsafe { xsx_xts_masks(page.as_mut_ptr(), 4095, [0u8; 16].as_ptr()) },
        0
    );
}
