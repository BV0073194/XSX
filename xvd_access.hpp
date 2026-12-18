#pragma once
#include "m17/boot_trace.hpp"
#include "image_auth.hpp"
enum class RecoveryState
{
    MissingTrustAnchor,
    AuthFailed,
    StagingFailed
};
struct RecoveryResult
{
    const RecoveryState state;
    int exitCode() const
    {
        switch (state)
        {
        case RecoveryState::MissingTrustAnchor:
            return 10;
        case RecoveryState::AuthFailed:
            return 9;
        default:
            return 1;
        }
    }
};
// No local issuer or executable authorization service is configured.
// A future provider must bind authorization to a specific verified image.
struct XboxProvider final
{
    RecoveryResult evaluate(int rc) const
    {
        if (rc == 0)
            return {RecoveryState::MissingTrustAnchor};
        if (rc == 5 || rc == 7 || rc == 8 || rc == 9)
            return {RecoveryState::AuthFailed};
        return {RecoveryState::StagingFailed};
    }
};
inline RecoveryResult inspectXboxRecovery(const wchar_t *path, m17::Trace &trace, const XboxProvider &provider,
                                          const wchar_t *comparison = nullptr)
{
    trace.log("[INFO] Xbox recovery / read-only staging");
    int rc = xbox::inspectUpdate(path, xbox::MediaMode::Loader, comparison);
    auto result = provider.evaluate(rc);
    if (rc)
        trace.logFail("[FAIL] Recovery verification stopped (%d)", rc);
    else
        trace.logWait("[WAIT] Publisher trust unprovisioned. No Xbox executable authorized or entered.");
    return result;
}
