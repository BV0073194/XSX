#pragma once
#include <array>
#include <optional>
#include <span>
#include "auth_receipt.hpp"
#include "boot_policy.hpp"
#include "media_session.hpp"
#include "telemetry.hpp"
#include "diagnostics.hpp"
#include "media_probe.hpp"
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
    StageDiagnostics events;

  public:
    AuthorizedHandoff(unsigned activeEpoch, std::span<const BYTE> kernelFile, std::span<const BYTE> os,
                      std::span<const BYTE> services, const ResearchTrustProvider &provider, bool emitTelemetry = true)
        : epoch(activeEpoch), emit(emitTelemetry)
    {
        const std::array<std::span<const BYTE>, 3> images{kernelFile, os, services};
        bool chainValid = true;
        for (unsigned i = 0; i < images.size(); ++i)
        {
            const auto domain = TrustDomain::ResearchEd25519;
            const bool valid = provider.epoch == epoch && session.seal(i, domain, images[i]) &&
                               verifyResearchMedia(i, images[i], epoch);
            receipts[i].emplace(provider.attest(i, domain, images[i], valid));
            chainValid &= valid;
            states[i] = valid ? DecisionStatus::MediaVerified : DecisionStatus::SignatureInvalid;
            if (emit)
                events.transition(i, valid ? StageState::Verified : StageState::Denied);
        }
        // A broken later stage blocks even the first transfer.
        if (!chainValid)
            receipts[0].reset();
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
            events.transition(stage, StageState::Authorized);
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
                events.transition(stage, StageState::Entered, rip);
            ++next;
        }
        return true;
    }

    bool complete() const { return next == receipts.size() && totalEntries == 24; }
    unsigned entriesObserved() const { return totalEntries; }
    DecisionStatus status(unsigned stage) const { return states.at(stage); }
    const AuthReceipt &receipt(unsigned stage) const { return receipts.at(stage).value(); }
    const MediaSession &media() const { return session; }
};
} // namespace m27
