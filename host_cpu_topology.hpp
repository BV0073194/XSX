#pragma once
#include <algorithm>
#include <tuple>
#include <vector>
#include <windows.h>

struct HostCpuSet
{
    ULONG id{};
    WORD group{};
    BYTE logicalProcessor{};
    BYTE core{};
    BYTE efficiencyClass{};
    bool parked{};
};

inline std::vector<HostCpuSet> selectHostCpuSets(unsigned count)
{
    ULONG bytes = 0;
    if (!GetSystemCpuSetInformation(nullptr, 0, &bytes, GetCurrentProcess(), 0) &&
        GetLastError() != ERROR_INSUFFICIENT_BUFFER)
        throw HRESULT_FROM_WIN32(GetLastError());
    if (bytes < sizeof(SYSTEM_CPU_SET_INFORMATION))
        throw HRESULT(E_FAIL);

    std::vector<BYTE> buffer(bytes);
    ULONG written = 0;
    if (!GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer.data()), bytes, &written,
                                    GetCurrentProcess(), 0))
        throw HRESULT_FROM_WIN32(GetLastError());
    if (written > buffer.size())
        throw HRESULT(E_FAIL);

    std::vector<HostCpuSet> candidates;
    for (size_t offset = 0; offset < written;)
    {
        auto remaining = written - offset;
        if (remaining < sizeof(SYSTEM_CPU_SET_INFORMATION))
            throw HRESULT(E_FAIL);
        auto info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buffer.data() + offset);
        if (info->Size < sizeof(SYSTEM_CPU_SET_INFORMATION) || info->Size > remaining)
            throw HRESULT(E_FAIL);
        if (info->Type == CpuSetInformation)
        {
            const auto &cpu = info->CpuSet;
            candidates.push_back(
                {cpu.Id, cpu.Group, cpu.LogicalProcessorIndex, cpu.CoreIndex, cpu.EfficiencyClass, cpu.Parked != 0});
        }
        offset += info->Size;
    }

    std::sort(candidates.begin(), candidates.end(), [](const HostCpuSet &a, const HostCpuSet &b) {
        return std::tuple(-int(a.efficiencyClass), a.parked, a.group, a.core, a.logicalProcessor) <
               std::tuple(-int(b.efficiencyClass), b.parked, b.group, b.core, b.logicalProcessor);
    });

    std::vector<HostCpuSet> physicalCores, siblings;
    for (const auto &cpu : candidates)
    {
        auto first = std::find_if(physicalCores.begin(), physicalCores.end(),
                                  [&](const HostCpuSet &other) { return other.group == cpu.group && other.core == cpu.core; });
        (first == physicalCores.end() ? physicalCores : siblings).push_back(cpu);
    }

    physicalCores.insert(physicalCores.end(), siblings.begin(), siblings.end());
    if (physicalCores.size() < count)
        throw HRESULT(E_NOT_SUFFICIENT_BUFFER);
    physicalCores.resize(count);
    return physicalCores;
}

inline void assignHostCpuSet(ULONG id)
{
    if (!SetThreadSelectedCpuSets(GetCurrentThread(), &id, 1))
        throw HRESULT_FROM_WIN32(GetLastError());
}
