#pragma once
#include "../m26/verifier.hpp"
#include "../m17/image_auth.hpp"
#include "../m21/package.hpp"
namespace m27
{
// Research media only. An inventory digest cannot become a signed boot receipt.
inline bool verifyResearchMedia(unsigned stage, std::span<const BYTE> bytes, unsigned epoch)
{
    if (epoch != m17::version)
        return false;
    if (stage == 0)
    {
        m17::Policy policy;
        return policy.evaluate(bytes, epoch).accepted;
    }
    if (stage != 1 && stage != 2)
        return false;
    const auto pinned = stage == 1 ? m20::package() : m21::package();
    return m26::verify(m26::ResearchPage{bytes}, pinned, m17::authenticate);
}
}
