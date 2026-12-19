#pragma once
#include <cstdint>
namespace m27
{
enum class StageState : uint8_t { Pending, Verified, Denied, Authorized, Entered };
constexpr const char *stageName(StageState value)
{
    switch (value)
    {
    case StageState::Pending: return "Pending";
    case StageState::Verified: return "MediaVerified";
    case StageState::Denied: return "SignatureInvalid";
    case StageState::Authorized: return "HandoffAuthorized";
    case StageState::Entered: return "EntryTaken";
    }
    return "Invalid";
}
}
