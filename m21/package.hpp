#pragma once
#include "abi.hpp"
namespace m21
{
namespace signedService
{
#include "m21/signed.inc"
static_assert(sizeof payload == 4096 && sizeof anchor == 32 && sizeof signature == 64);
} // namespace signedService
inline m20::Package package()
{
    m20::Package b{};
    memcpy(b.data(), signedService::anchor, 32);
    memcpy(b.data() + 32, signedService::signature, 64);
    memcpy(b.data() + 512, signedService::payload, 4096);
    return b;
}
} // namespace m21
