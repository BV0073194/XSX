#pragma once
#include <span>
#include <bcrypt.h>
#include "xvd_signature.hpp"

// These receipts describe stored XVD bytes only. No executable or publisher is
// authenticated by matching a file's own tree or a caller-supplied diagnostic key.
namespace image_auth
{
enum class Header
{
    Unchecked,
    DiagnosticMatch,
    Rejected
};
struct AuthReceipt
{
    const array<BYTE, 32> digest;
    const unsigned treeStatus, pages;
    const Header header;
    bool intact() const
    {
        return !treeStatus && pages && header != Header::Rejected;
    }
};
inline AuthReceipt verify(span<BYTE> bytes, const xvd::PublicKey *comparison = nullptr)
{
    array<BYTE, 32> digest{};
    if (bytes.size() < 4096 || bytes.size() > MAXDWORD)
        return {digest, 1, 0, Header::Rejected};
    struct HashContext
    {
        BCRYPT_ALG_HANDLE alg{};
        BCRYPT_HASH_HANDLE hash{};
        ~HashContext()
        {
            if (hash)
                BCryptDestroyHash(hash);
            if (alg)
                BCryptCloseAlgorithmProvider(alg, 0);
        }
    } ctx;
    require(BCryptOpenAlgorithmProvider(&ctx.alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0);
    require(BCryptCreateHash(ctx.alg, &ctx.hash, nullptr, 0, nullptr, 0, 0) == 0);
    require(BCryptHashData(ctx.hash, bytes.data(), ULONG(bytes.size()), 0) == 0);
    require(BCryptFinishHash(ctx.hash, digest.data(), 32, 0) == 0);
    unsigned pages{};
    unsigned status =
        xbox::recovery_stage::xsx_xvd_tree(bytes.data(), bytes.size(), xbox::recovery_stage::pageHash, &pages);
    auto header = !comparison                                       ? Header::Unchecked
                  : comparison->matches(bytes.data(), bytes.size()) ? Header::DiagnosticMatch
                                                                    : Header::Rejected;
    return {digest, status, pages, header};
}
} // namespace image_auth
