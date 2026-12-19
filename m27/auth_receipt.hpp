#pragma once
#include <cstdint>
#include "../m17/image_auth.hpp"

namespace m27
{
enum class TrustDomain
{
    ResearchEd25519,
    XboxRsa4096
};

inline const char *toString(TrustDomain domain)
{
    switch (domain)
    {
    case TrustDomain::ResearchEd25519: return "RESEARCH";
    case TrustDomain::XboxRsa4096: return "XBOX";
    }
    return "UNKNOWN";
}

enum class DecisionStatus
{
    MediaVerified,
    KeyUnavailable,
    SignatureInvalid,
    SignatureMatched,
    PublisherUntrusted,
    PlatformUnavailable,
    HandoffAuthorized,
    ExecutionEntered
};

inline const char *toString(DecisionStatus status)
{
    switch (status)
    {
    case DecisionStatus::MediaVerified: return "MEDIA_VERIFIED";
    case DecisionStatus::KeyUnavailable: return "KEY_UNAVAILABLE";
    case DecisionStatus::SignatureInvalid: return "SIGNATURE_INVALID";
    case DecisionStatus::SignatureMatched: return "SIGNATURE_MATCHED";
    case DecisionStatus::PublisherUntrusted: return "PUBLISHER_UNTRUSTED";
    case DecisionStatus::PlatformUnavailable: return "PLATFORM_UNAVAILABLE";
    case DecisionStatus::HandoffAuthorized: return "HANDOFF_AUTHORIZED";
    case DecisionStatus::ExecutionEntered: return "EXECUTION_ENTERED";
    }
    return "UNKNOWN";
}

// Immutable authentication result bound to a single image digest, stage, epoch, and trust domain.
struct AuthReceipt
{
    const TrustDomain domain;
    const unsigned stage;
    const unsigned epoch;
    const m17::Digest digest;
    const DecisionStatus status;
    const bool signatureVerified;
    const bool publisherTrusted;
    const uint64_t bytes;

    bool matches(const m17::Digest &actual, unsigned expectedStage, unsigned expectedEpoch) const
    {
        return stage == expectedStage && epoch == expectedEpoch && digest == actual;
    }
};
} // namespace m27
