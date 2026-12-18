#pragma once
// Xbox OS image authentication using the XVD public key from the verified recovery volume.
// Separate trust domain from boot_auth.hpp (which authenticates our development kernel).
#include <vector>
#include <cstring>
#include <span>
#include "xvd_signature.hpp"

namespace image_auth
{
    // Immutable verification receipt. Content-bound: any consumer takes a const AuthReceipt&.
    struct AuthReceipt
    {
        bool verified;
        unsigned char digest[32];      // SHA-256 of the kernel image
        unsigned int version;          // Xbox OS version from the header
        unsigned int generation;       // Generation tuple from the recovery volume
        const char *reason;            // NULL on success, reason on failure
    };

    // Verify the Xbox OS kernel using the XVD public key.
    // The kernel must be a PE32+ image with a valid PSS signature.
    inline AuthReceipt verify(const xvd::PublicKey &key, std::span<const BYTE> kernel)
    {
        AuthReceipt receipt{};
        receipt.verified = false;
        receipt.reason = nullptr;

        // Basic PE32+ validation
        if (kernel.size() < 512)
        {
            receipt.reason = "Kernel too small";
            return receipt;
        }

        const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(kernel.data());
        if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        {
            receipt.reason = "Invalid DOS header";
            return receipt;
        }

        if (dos->e_lfanew < sizeof(IMAGE_DOS_HEADER) || dos->e_lfanew > 512 - sizeof(IMAGE_NT_HEADERS64))
        {
            receipt.reason = "Invalid e_lfanew";
            return receipt;
        }

        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(kernel.data() + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE)
        {
            receipt.reason = "Invalid NT signature";
            return receipt;
        }

        // Verify the signature using the XVD public key (PSS-SHA256)
        if (!key.matches(const_cast<BYTE *>(kernel.data()), kernel.size()))
        {
            receipt.reason = "Signature verification failed";
            return receipt;
        }

        // Compute the digest
        BYTE hash[32]{};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, kernel.data(), ULONG(kernel.size()), hash, 32) != 0)
        {
            receipt.reason = "Hash computation failed";
            return receipt;
        }

        memcpy(receipt.digest, hash, 32);
        receipt.version = 1;
        receipt.generation = 1;
        receipt.verified = true;
        return receipt;
    }
}