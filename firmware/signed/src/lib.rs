#![no_std]
use ed25519_dalek::{Signature, VerifyingKey};
use sha2::{Digest, Sha256};
#[panic_handler]
fn panic(_: &core::panic::PanicInfo) -> ! {
    loop {
        core::hint::spin_loop()
    }
}
#[no_mangle]
pub unsafe extern "C" fn authenticate(
    data: *const u8,
    n: usize,
    key: &[u8; 32],
    sig: &[u8; 64],
    hash: &mut [u8; 32],
) -> bool {
    let bytes = core::slice::from_raw_parts(data, n);
    *hash = Sha256::digest(bytes).into();
    VerifyingKey::from_bytes(key)
        .is_ok_and(|k| k.verify_strict(bytes, &Signature::from_bytes(sig)).is_ok())
}
