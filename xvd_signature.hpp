#pragma once
// Diagnostic key comparison only. Never authorizes boot or changes a trust store.
#include <vector>
#include <cstring>
#include <windows.h>
#include <bcrypt.h>
namespace xvd
{
struct PublicKey
{
    BCRYPT_KEY_HANDLE handle{};
    PublicKey() = default;
    PublicKey(const PublicKey &) = delete;
    PublicKey &operator=(const PublicKey &) = delete;
    ~PublicKey()
    {
        if (handle)
            BCryptDestroyKey(handle);
    }
    bool import(std::vector<BYTE> &blob)
    {
        if (handle || blob.size() < sizeof(BCRYPT_RSAKEY_BLOB))
            return false;
        BCRYPT_RSAKEY_BLOB h{};
        memcpy(&h, blob.data(), sizeof h);
        if (h.Magic != BCRYPT_RSAPUBLIC_MAGIC || h.BitLength != 4096 || h.cbModulus != 512 || h.cbPrime1 ||
            h.cbPrime2 || !h.cbPublicExp || h.cbPublicExp > 8 || blob.size() != sizeof h + h.cbPublicExp + 512)
            return false;
        return BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, nullptr, BCRYPT_RSAPUBLIC_BLOB, &handle, blob.data(),
                                   ULONG(blob.size()), 0) == 0;
    }
    bool load(const wchar_t *path)
    {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return false;
        std::vector<BYTE> blob(545);
        DWORD n{};
        bool ok = GetFileType(f) == FILE_TYPE_DISK && ReadFile(f, blob.data(), DWORD(blob.size()), &n, nullptr);
        CloseHandle(f);
        if (!ok || n >= blob.size())
            return false;
        blob.resize(n);
        return import(blob);
    }
    bool matches(BYTE *header, UINT64 bytes) const
    {
        if (!handle || bytes < 4096)
            return false;
        BYTE hash[32]{};
        require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, header + 512, 3584, hash, 32) == 0);
        BCRYPT_PSS_PADDING_INFO padding{BCRYPT_SHA256_ALGORITHM, 32};
        return BCryptVerifySignature(handle, &padding, hash, 32, header, 512, BCRYPT_PAD_PSS) == 0;
    }
};
} // namespace xvd
