#pragma once
#include "auth_receipt.hpp"

namespace m27
{
struct PolicyDecision
{
    DecisionStatus status;
    bool authorized;
    const char *reason;
};

// Enforces strict trust-domain separation, epoch binding, signature verification, and publisher trust.
struct BootPolicy final
{
    PolicyDecision evaluate(const AuthReceipt &receipt, TrustDomain targetDomain, unsigned expectedStage,
                            unsigned expectedEpoch, const m17::Digest &actualDigest) const
    {
        if (receipt.domain != targetDomain)
            return {DecisionStatus::PublisherUntrusted, false, "cross-domain credential denied"};
        if (!receipt.matches(actualDigest, expectedStage, expectedEpoch))
            return {DecisionStatus::SignatureInvalid, false, "receipt digest, stage, or epoch mismatch"};
        if (!receipt.signatureVerified)
            return {DecisionStatus::SignatureInvalid, false, "signature not verified"};
        if (!receipt.publisherTrusted)
            return {DecisionStatus::PublisherUntrusted, false, "publisher trust unprovisioned"};
        return {DecisionStatus::HandoffAuthorized, true, "authorized for target domain"};
    }

    bool canExecuteXbox(const AuthReceipt &receipt, unsigned expectedStage, unsigned expectedEpoch,
                        const m17::Digest &actualDigest, bool platformAvailable) const
    {
        const auto decision =
            evaluate(receipt, TrustDomain::XboxRsa4096, expectedStage, expectedEpoch, actualDigest);
        return decision.authorized && platformAvailable;
    }
};
} // namespace m27
