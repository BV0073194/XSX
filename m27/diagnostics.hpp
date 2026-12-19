#pragma once
#include "status.hpp"
#include <array>
#include <cstdio>
namespace m27
{
// State is scoped to one measured boot. VP observations are aggregated only
// after the eighth distinct entry; there is no synthetic processor number 8.
class StageDiagnostics
{
    std::array<StageState, 3> last{};
public:
    void transition(unsigned stage, StageState state, uint64_t rip = 0)
    {
        auto &previous = last.at(stage);
        if (previous == state)
            return;
        previous = state;
        printf("M27 stage%u %s %llx\n", stage + 1, stageName(state),
               static_cast<unsigned long long>(rip));
        fflush(stdout);
    }
};
}
