#pragma once
#include <span>
#include "auth_receipt.hpp"
#include "../m17/image_auth.hpp"

namespace m27
{
// Evaluates research Ed25519 artifacts against the build-pinned research trust domain only.
// Cannot issue trusted receipts for XboxRsa4096 artifacts.
struct ResearchTrustProvider final
{
    unsigned epoch;
    explicit ResearchTrustProvider(unsigned activeEpoch) : epoch(activeEpoch) {}

    AuthReceipt attest(unsigned stage, TrustDomain claimedDomain, std::span<const BYTE> bytes,
                       bool signatureVerified) const
    {
        const auto hash = m17::digest(bytes);
        if (claimedDomain != TrustDomain::ResearchEd25519)
            return AuthReceipt{claimedDomain, stage, epoch, hash, DecisionStatus::PublisherUntrusted, false, false,
                               bytes.size()};
        if (!signatureVerified)
            return AuthReceipt{TrustDomain::ResearchEd25519, stage, epoch, hash, DecisionStatus::SignatureInvalid,
                               false, false, bytes.size()};
        return AuthReceipt{TrustDomain::ResearchEd25519, stage, epoch, hash, DecisionStatus::SignatureMatched, true,
                           true, bytes.size()};
    }
};

// Evaluates Xbox recovery verification outcomes without mutating trust stores or forging authorization.
// Always separates media integrity / comparison results from publisher authorization and platform readiness.
struct XboxTrustProvider final
{
    struct Assessment
    {
        DecisionStatus media;
        DecisionStatus signature;
        DecisionStatus publisher;
        DecisionStatus platform;
        bool executionAuthorized;
    };

    Assessment assess(int recoveryExitCode, bool keySupplied, bool signatureMatched) const
    {
        if (recoveryExitCode == 0 || recoveryExitCode == 10)
        {
            const auto sig = !keySupplied ? DecisionStatus::KeyUnavailable
                             : signatureMatched ? DecisionStatus::SignatureMatched
                                                : DecisionStatus::SignatureInvalid;
            return Assessment{
                DecisionStatus::MediaVerified,
                sig,
                DecisionStatus::PublisherUntrusted,
                DecisionStatus::PlatformUnavailable,
                false};
        }
        if (recoveryExitCode == 8 || recoveryExitCode == 9)
        {
            return Assessment{
                DecisionStatus::MediaVerified,
                DecisionStatus::SignatureInvalid,
                DecisionStatus::PublisherUntrusted,
                DecisionStatus::PlatformUnavailable,
                false};
        }
        return Assessment{
            DecisionStatus::PlatformUnavailable,
            DecisionStatus::KeyUnavailable,
            DecisionStatus::PublisherUntrusted,
            DecisionStatus::PlatformUnavailable,
            false};
    }

    AuthReceipt attest(unsigned stage, unsigned epoch, const m17::Digest &hash, uint64_t bytes, int recoveryExitCode,
                       bool keySupplied, bool signatureMatched) const
    {
        const auto a = assess(recoveryExitCode, keySupplied, signatureMatched);
        return AuthReceipt{TrustDomain::XboxRsa4096, stage, epoch, hash, a.publisher,
                           a.signature == DecisionStatus::SignatureMatched, false, bytes};
    }
};
} // namespace m27
