#pragma once
#include <cstdio>
#include <cstdint>
#include "auth_receipt.hpp"

namespace m27
{
struct ExecutionEvidence
{
    TrustDomain domain;
    unsigned stage;
    unsigned vp;
    uint64_t rip;
    DecisionStatus status;
};

// Emits structured live diagnostics consumed by the M27 dashboard and saved in execution.log.
struct Telemetry final
{
    static void emitState(TrustDomain domain, const char *component, DecisionStatus status, const char *detail = nullptr)
    {
        if (detail && *detail)
            printf("STATE %s %s %s %s\n", toString(domain), component, toString(status), detail);
        else
            printf("STATE %s %s %s\n", toString(domain), component, toString(status));
    }

    static void emitEntry(const ExecutionEvidence &ev)
    {
        char comp[16]{};
        snprintf(comp, sizeof comp, "stage%u", ev.stage + 1);
        char detail[48]{};
        snprintf(detail, sizeof detail, "vp=%u rip=0x%llx", ev.vp, static_cast<unsigned long long>(ev.rip));
        emitState(ev.domain, comp, ev.status, detail);
    }
};
} // namespace m27
