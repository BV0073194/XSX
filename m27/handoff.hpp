#pragma once
#include <array>
#include <optional>
#include <span>
#include "auth_receipt.hpp"
#include "boot_policy.hpp"
#include "media_session.hpp"
#include "telemetry.hpp"
#include "trust_provider.hpp"

namespace m27
{
// Manages authorized execution transfers across the 3-stage research boot chain.
// Every stage requires: sealed media session match, valid domain-scoped AuthReceipt,
// BootPolicy authorization, strict stage order, single consumption, and 8 unique VP entries.
class AuthorizedHandoff
{
    BootPolicy policy;
    MediaSession session;
    std::array<std::optional<AuthReceipt>, 3> receipts{};
    std::array<DecisionStatus, 3> states{DecisionStatus::MediaVerified, DecisionStatus::MediaVerified,
                                         DecisionStatus::MediaVerified};
    unsigned epoch;
    unsigned next = 0;
    unsigned seen = 0;
    unsigned totalEntries = 0;
    bool active = false;
    bool emit;

  public:
    AuthorizedHandoff(unsigned activeEpoch, std::span<const BYTE> kernelFile, std::span<const BYTE> os,
                      std::span<const BYTE> services, const ResearchTrustProvider &provider, bool emitTelemetry = true)
        : epoch(activeEpoch), emit(emitTelemetry)
    {
        session.seal(0, TrustDomain::ResearchEd25519, kernelFile);
        session.seal(1, TrustDomain::ResearchEd25519, os);
        session.seal(2, TrustDomain::ResearchEd25519, services);
        receipts[0].emplace(provider.attest(0, TrustDomain::ResearchEd25519, kernelFile, true));
        receipts[1].emplace(provider.attest(1, TrustDomain::ResearchEd25519, os, true));
        receipts[2].emplace(provider.attest(2, TrustDomain::ResearchEd25519, services, true));
        if (emit)
        {
            for (unsigned i = 0; i < 3; ++i)
            {
                char comp[16]{};
                snprintf(comp, sizeof comp, "stage%u", i + 1);
                Telemetry::emitState(TrustDomain::ResearchEd25519, comp, DecisionStatus::MediaVerified);
            }
        }
    }

    PolicyDecision authorize(unsigned stage, std::span<const BYTE> bytes, TrustDomain targetDomain)
    {
        if (active || stage != next || stage >= receipts.size() || !receipts[stage])
            return {DecisionStatus::SignatureInvalid, false, "stage out of order or already consumed"};
        if (!session.verify(stage, targetDomain, bytes))
            return {DecisionStatus::SignatureInvalid, false, "media session digest mismatch"};
        const auto decision =
            policy.evaluate(*receipts[stage], targetDomain, stage, epoch, m17::digest(bytes));
        if (!decision.authorized)
            return decision;
        active = true;
        seen = 0;
        states[stage] = DecisionStatus::HandoffAuthorized;
        if (emit)
        {
            char comp[16]{};
            snprintf(comp, sizeof comp, "stage%u", stage + 1);
            Telemetry::emitState(targetDomain, comp, DecisionStatus::HandoffAuthorized, decision.reason);
        }
        return decision;
    }

    bool begin(unsigned stage, std::span<const BYTE> bytes)
    {
        return authorize(stage, bytes, TrustDomain::ResearchEd25519).authorized;
    }

    bool observed(unsigned stage, unsigned vp, uint64_t rip = 0)
    {
        if (!active || stage != next || vp >= 8 || (seen & (1u << vp)))
            return false;
        seen |= 1u << vp;
        ++totalEntries;
        if (seen == 0xff)
        {
            active = false;
            states[stage] = DecisionStatus::ExecutionEntered;
            if (emit)
            {
                Telemetry::emitEntry(ExecutionEvidence{TrustDomain::ResearchEd25519, stage, 8, rip,
                                                       DecisionStatus::ExecutionEntered});
            }
            ++next;
        }
        return true;
    }

    bool complete() const { return next == receipts.size() && totalEntries == 24; }
    unsigned entriesObserved() const { return totalEntries; }
    DecisionStatus status(unsigned stage) const { return states.at(stage); }
    const AuthReceipt &receipt(unsigned stage) const { return *receipts.at(stage); }
    const MediaSession &media() const { return session; }
};
} // namespace m27
