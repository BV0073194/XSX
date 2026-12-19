#pragma once
#include "m17/boot_trace.hpp"
#include "image_auth.hpp"

// Media validation and execution authorization are separate decisions.
// The first 512 bytes are the signature input to PublicKey::matches.
// --public-key supplies a comparison key, never a publisher trust anchor.
enum class MediaState { StagingFailed, IntegrityFailed, ComparisonFailed, StagingVerified };
enum class RecoveryState { MissingTrustAnchor, AuthFailed, StagingFailed };

struct RecoveryResult
{
    const MediaState media;
    const RecoveryState state;
    int exitCode() const
    {
        switch (state)
        {
        case RecoveryState::MissingTrustAnchor: return 10;
        case RecoveryState::AuthFailed: return 9;
        case RecoveryState::StagingFailed: return 1;
        }
        return 1;
    }
};

struct XboxProvider final
{
    RecoveryResult evaluate(int rc) const
    {
        if (rc == 0)
            return {MediaState::StagingVerified, RecoveryState::MissingTrustAnchor};
        if (rc == 5 || rc == 7)
            return {MediaState::IntegrityFailed, RecoveryState::AuthFailed};
        if (rc == 8 || rc == 9)
            return {MediaState::ComparisonFailed, RecoveryState::AuthFailed};
        return {MediaState::StagingFailed, RecoveryState::StagingFailed};
    }
};

inline RecoveryResult inspectXboxRecovery(const wchar_t *path, m17::Trace &trace, const XboxProvider &provider,
                                          const wchar_t *comparison = nullptr)
{
    trace.log("[INFO] Xbox recovery / read-only staging");
    // The staging VM owns the XVD buffers. No executable image survives its teardown.
    int rc = xbox::inspectUpdate(path, xbox::MediaMode::Loader, comparison);
    const auto result = provider.evaluate(rc);
    if (result.media != MediaState::StagingVerified)
        trace.logFail("[FAIL] Recovery verification stopped (%d)", rc);
    else
        trace.logWait("[WAIT] Publisher trust unprovisioned. No Xbox executable authorized or entered.");
    return result;
}
