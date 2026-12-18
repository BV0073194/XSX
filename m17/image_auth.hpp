#pragma once
#include <span>
namespace m17
{
namespace lab
{
#include "m17/signed.inc"
static_assert(sizeof root == 32 && sizeof cert == 48 && sizeof proof == 64 && sizeof signature == 64);
} // namespace lab
extern "C" bool authenticate(const BYTE *, size_t, const BYTE *, const BYTE *, BYTE *);
using Digest = array<BYTE, 32>;
inline Digest digest(span<const BYTE> b)
{
    Digest d{};
    require(b.size() <= MAXDWORD && BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<BYTE *>(b.data()),
                                               ULONG(b.size()), d.data(), 32) == 0);
    return d;
}
class Policy;
class AuthReceipt
{
    friend class Policy;
    AuthReceipt(Digest d, Digest issuerId, unsigned g, bool ok)
        : content(d), issuer(issuerId), generation(g), accepted(ok)
    {
    }

  public:
    const Digest content, issuer;
    const unsigned generation;
    const bool accepted;
};
// Private research certificate format. No retail trust or fallback to the probe key.
class Policy
{
    optional<AuthReceipt> cached;

  public:
    unsigned evaluations{};
    AuthReceipt evaluate(span<const BYTE> bytes, unsigned generation)
    {
        auto id = digest(bytes), issuer = digest(lab::root);
        if (cached && cached->content == id && cached->generation == generation && cached->issuer == issuer)
            return *cached;
        ++evaluations;
        Digest tmp{};
        bool ok = generation == version && bytes.size() == sizeof lab::payload &&
                  !memcmp(lab::cert, "XSX-LAB-17-AMD64", 16) &&
                  authenticate(lab::cert, sizeof lab::cert, lab::root, lab::proof, tmp.data()) &&
                  authenticate(bytes.data(), bytes.size(), lab::cert + 16, lab::signature, tmp.data()) && tmp == id;
        unsigned header[] = {magic, 1, unsigned(bytes.size() - 4096), version};
        ok = ok && !memcmp(bytes.data(), header, sizeof header);
        return cached.emplace(AuthReceipt(id, issuer, generation, ok));
    }
};
} // namespace m17
