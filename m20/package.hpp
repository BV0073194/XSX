#pragma once
#include "abi.hpp"
namespace m20
{
namespace second
{
#include "m20/signed.inc"
static_assert(sizeof payload == 4096 && sizeof anchor == 32 && sizeof signature == 64);
} // namespace second
enum class Mode
{
    Legacy,
    Live,
    Offline,
    Corrupt,
    WrongKey
};
using Package = array<BYTE, 512 * sectors>;
inline Package package()
{
    Package bytes{};
    memcpy(bytes.data(), second::anchor, 32);
    memcpy(bytes.data() + 32, second::signature, 64);
    memcpy(bytes.data() + 512, second::payload, 4096);
    return bytes;
}
} // namespace m20
