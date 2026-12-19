#pragma once
#include <span>
#include "../xvd_signature.hpp"

namespace m26
{
// Dispatch by the artifact type. Neither branch retries with the other algorithm.
enum class Comparison { Unchecked, InvalidKey, InvalidHeader, Mismatch, Match };
struct XvdHeader
{
    BYTE *data;
    UINT64 bytes;
};
inline Comparison verify(XvdHeader header, const xvd::PublicKey *key)
{
    if (!header.data || header.bytes < 4096 || memcmp(header.data + 512, "msft-xvd", 8))
        return Comparison::InvalidHeader;
    if (!key)
        return Comparison::Unchecked;
    if (!key->handle)
        return Comparison::InvalidKey;
    return key->matches(header.data, header.bytes) ? Comparison::Match : Comparison::Mismatch;
}

struct ResearchPage
{
    std::span<const BYTE> package;
};
// The root comes exclusively from the built-in signed research release.
template<class EdVerifier>
bool verify(ResearchPage page, std::span<const BYTE> pinned, EdVerifier checkSignature)
{
    constexpr size_t length = 512 + 4096;
    if (page.package.size() != length || pinned.size() != length)
        return false;
    BYTE hash[32]{};
    return checkSignature(page.package.data()+512, 4096, pinned.data(), page.package.data()+32, hash)
        && !memcmp(page.package.data(), pinned.data(), length);
}
}
