#pragma once
#include <array>
#include <span>
#include "auth_receipt.hpp"
#include "../m17/image_auth.hpp"

namespace m27
{
// Preserves verified media digests and byte lengths for the lifetime of a boot session.
class MediaSession
{
    struct Entry
    {
        TrustDomain domain{};
        m17::Digest digest{};
        uint64_t bytes{};
        bool sealed = false;
    };
    std::array<Entry, 3> entries{};

  public:
    bool seal(unsigned stage, TrustDomain domain, std::span<const BYTE> bytes)
    {
        if (stage >= entries.size() || entries[stage].sealed || bytes.empty())
            return false;
        entries[stage] = Entry{domain, m17::digest(bytes), bytes.size(), true};
        return true;
    }

    bool verify(unsigned stage, TrustDomain domain, std::span<const BYTE> bytes) const
    {
        if (stage >= entries.size() || !entries[stage].sealed)
            return false;
        const auto &e = entries[stage];
        return e.domain == domain && e.bytes == bytes.size() && e.digest == m17::digest(bytes);
    }

    bool sealed(unsigned stage) const { return stage < entries.size() && entries[stage].sealed; }

    m17::Digest digestOf(unsigned stage) const { return entries.at(stage).digest; }

    TrustDomain domainOf(unsigned stage) const { return entries.at(stage).domain; }
};
} // namespace m27
