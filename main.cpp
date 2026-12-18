#define NOMINMAX
#include <algorithm>
#include <array>
#include <atomic>
#include <d3d12.h>
#include <dstorage.h>
#include <dxgi1_6.h>
#include <intrin.h>
#include <iostream>
#include <map>
#include <thread>
#include <vector>
#include <windows.h>
#include <winhvplatform.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using namespace std;
void check(HRESULT hr)
{
    if (FAILED(hr))
        throw hr;
}
void require(bool ok)
{
    if (!ok)
        throw HRESULT(E_FAIL);
}

unsigned detect()
{
    int brand[12]{};
    for (int i = 0; i < 3; i++)
        __cpuid(brand + 4 * i, 0x80000002 + i);
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    require(GlobalMemoryStatusEx(&m));
    cout << reinterpret_cast<char *>(brand) << " RAM MiB " << (m.ullTotalPhys >> 20) << endl;
    DWORD n = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &n);
    vector<BYTE> buf(n);
    require(GetLogicalProcessorInformationEx(RelationProcessorCore,
                                             (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &n));
    map<int, unsigned> classes;
    unsigned count = 0;
    for (DWORD i = 0; i < n;)
    {
        auto p = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + i);
        classes[p->Processor.EfficiencyClass]++;
        count++;
        i += p->Size;
    }
    for (auto [id, num] : classes)
        cout << "Efficiency class " << id << " cores " << num << endl;
    return clamp(count > 2 ? count - 2 : 1u, 1u, 32u);
}

// One producer per logical lane. Capacity must divide into whole lane groups.
struct alignas(64) Slot
{
    atomic<unsigned> turn{};
    array<unsigned, 4096> data;
};
void awaitTurn(Slot &s, unsigned expected)
{
    for (auto t = s.turn.load(); t != expected; t = s.turn.load())
        s.turn.wait(t);
}
uint64_t run(unsigned lanes, unsigned depth, unsigned jobs)
{
    const unsigned cap = lanes * depth;
    auto ring = make_unique<Slot[]>(cap);
    vector<jthread> workers;
    auto begin = chrono::steady_clock::now();
    for (unsigned lane = 0; lane < lanes; lane++)
    {
        workers.emplace_back([&, lane] {
            for (unsigned i = lane; i < jobs; i += lanes)
            {
                auto &s = ring[i % cap];
                awaitTurn(s, 2 * (i / cap));
                for (unsigned j = 0; j < s.data.size(); j++)
                    s.data[j] = (i * 2654435761u) ^ j;
                s.turn.store(2 * (i / cap) + 1);
                s.turn.notify_one();
            }
        });
    }
    uint64_t hash = 0;
    for (unsigned i = 0; i < jobs; i++)
    {
        auto &s = ring[i % cap];
        awaitTurn(s, 2 * (i / cap) + 1);
        unsigned sum = 0;
        for (auto x : s.data)
            sum += x;
        hash = hash * 131 + sum + s.data.front();
        s.turn.store(2 * (i / cap) + 2);
        s.turn.notify_one();
    }
    workers.clear();
    double seconds = chrono::duration<double>(chrono::steady_clock::now() - begin).count();
    cout << lanes << " lanes " << cap << " slots " << jobs * sizeof(Slot::data) / 1e9 / seconds
         << " payload GB/s checksum " << hash << endl;
    return hash;
}

#include "watchdog.hpp"
int guest()
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
    {
        cout << "Hypervisor absent\n";
        return 77;
    }
    struct VM
    {
        WHV_PARTITION_HANDLE h{};
        void *page{};
        bool vp = false;
        ~VM()
        {
            if (vp)
                WHvDeleteVirtualProcessor(h, 0);
            if (h)
                WHvDeletePartition(h);
            if (page)
                VirtualFree(page, 0, MEM_RELEASE);
        }
    } vm;
    check(WHvCreatePartition(&vm.h));
    UINT32 one = 1;
    check(WHvSetPartitionProperty(vm.h, WHvPartitionPropertyCodeProcessorCount, &one, sizeof one));
    check(WHvSetupPartition(vm.h));
    vm.page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    require(vm.page != nullptr);
    // Guest bytes only, see GUEST-LICENSE.txt
    // bits 16: mov ax,40 / add ax,2 / hlt
    constexpr BYTE code[] = {0xb8, 40, 0, 0x83, 0xc0, 2, 0xf4};
    memcpy(static_cast<BYTE *>(vm.page) + 4080, code, sizeof code);
    check(WHvMapGpaRange(vm.h, vm.page, 0x1000ULL, 4096, WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute));
    check(WHvCreateVirtualProcessor(vm.h, 0, 0));
    vm.vp = true;
    WHV_REGISTER_NAME regs[] = {WHvX64RegisterCs, WHvX64RegisterRip, WHvX64RegisterRflags};
    WHV_REGISTER_VALUE values[3]{};
    values[0].Segment.Base = 0;
    values[0].Segment.Limit = 0xffff;
    values[0].Segment.Attributes = 0x9b;
    values[1].Reg64 = 0x1ff0;
    values[2].Reg64 = 2;
    check(WHvSetVirtualProcessorRegisters(vm.h, 0, regs, 3, values));
    WHV_RUN_VP_EXIT_CONTEXT exit{};
    check(boundedRun(vm.h, 0, &exit));
    cout << "WHP exit " << exit.ExitReason << endl;
    if (exit.ExitReason == WHvRunVpExitReasonMemoryAccess)
        cout << "GPA " << hex << exit.MemoryAccess.Gpa << endl;
    require(exit.ExitReason == WHvRunVpExitReasonX64Halt);
    WHV_REGISTER_NAME name = WHvX64RegisterRax;
    WHV_REGISTER_VALUE val{};
    check(WHvGetVirtualProcessorRegisters(vm.h, 0, &name, 1, &val));
    require(val.Reg16 == 42);
    cout << "Guest AX=42\n";
    return 0;
}
void storage()
{
    static array<BYTE, 65536> src{}, dst{};
    for (unsigned i = 0; i < src.size(); i++)
        src[i] = BYTE(i * 31);
    ComPtr<IDStorageFactory> f;
    check(DStorageGetFactory(IID_PPV_ARGS(&f)));
    DSTORAGE_QUEUE_DESC d{};
    d.SourceType = DSTORAGE_REQUEST_SOURCE_MEMORY;
    d.Capacity = DSTORAGE_MIN_QUEUE_CAPACITY;
    ComPtr<IDStorageQueue> q;
    check(f->CreateQueue(&d, IID_PPV_ARGS(&q)));
    ComPtr<IDStorageStatusArray> status;
    check(f->CreateStatusArray(1, "copy", IID_PPV_ARGS(&status)));
    DSTORAGE_REQUEST r{};
    r.Options.SourceType = d.SourceType;
    r.Options.DestinationType = DSTORAGE_REQUEST_DESTINATION_MEMORY;
    r.Source.Memory = {src.data(), 65536};
    r.Destination.Memory = {dst.data(), 65536};
    r.UncompressedSize = 65536;
    q->EnqueueRequest(&r);
    q->EnqueueStatus(status.Get(), 0);
    q->Submit();
    for (int i = 0; i < 5000 && !status->IsComplete(0); i++)
        Sleep(1);
    check(status->GetHResult(0));
    require(src == dst);
    cout << "DirectStorage verify" << endl;
}
void gpu()
{
    ComPtr<ID3D12Factory4> f;
    check(D3D12CreateFactory(IID_PPV_ARGS(&f)));
    ComPtr<ID3D12Device> device;
    check(f->CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
    cout << "D3D12 device " << device.Get() << endl;
    ID3D12CommandQueue *queue = nullptr;
    check(device->CreateCommandQueue({D3D12_COMMAND_LIST_TYPE_DIRECT}, IID_PPV_ARGS(&queue)));
    ComPtr<ID3D12DescriptorHeap> heap;
    check(device->CreateDescriptorHeap({1, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 0}, IID_PPV_ARGS(&heap)));
    UINT64 handle = heap->GetCPUDescriptorHandleForHeapStart().ptr;
    ComPtr<ID3D12GraphicsCommandList> list;
    check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, nullptr, nullptr, IID_PPV_ARGS(&list)));
    ComPtr<ID3D12Resource> resource;
    check(device->CreateCommittedResource({nullptr, D3D12_HEAP_TYPE_DEFAULT, D3D12_PAGE_PROPERTY_COMMITTED,
                                              D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_L0,
                                              {8, 8, 1, 1}, 1, 1, 0.0f, D3D12_RESOURCE_FLAGS_NONE},
                                          D3D12_CLEAR_TYPE::D3D12_CLEAR_TYPE_DEPTH_STENCIL,
                                          {1.0f, 0}, IID_PPV_ARGS(&resource)));
    D3D12_CPU_DESCRIPTOR_HANDLE heapHandle = heap->GetCPUDescriptorHandleForHeapStart();
    list->ClearUnorderedAccessViewFloat(heapHandle, nullptr);
    list->ResourceBarrier(1, &{D3D12_RESOURCE_BARRIER_DESC{
        D3D12_RESOURCE_BARRIER_TYPE_TRANSITION,
        D3D12_RESOURCE_BARRIER_FLAGS_NONE,
        {resource.Get(), D3D12_RESOURCE_BARRIER_FLAG_NONE,
         D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS}}});
    list->ClearDepthStencilView(heapHandle, D3D12_CLEAR_FLAG_DEPTH, 0.0f, 0, nullptr);
    ID3D12Fence *fence = nullptr;
    check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    ID3D12CommandQueue *lists[] = {list.Get()};
    q->ExecuteCommandLists(1, lists);
    check(q->Signal(fence.Get(), 1));
    for (int i = 0; i < 5000 && !fence->GetCompletedValue(); i++)
        Sleep(1);
    require(fence->GetCompletedValue() == 1);
    cout << "D3D12 clear completed\n";
}
#include "boot.hpp"
#include "vm64.hpp"
#include "diagnostics.hpp"
#include "linuxvm.hpp"
#include "smplinux.hpp"
#include "xbox_vm_config.hpp"
#include "platform_services.hpp"
#include "xvd_access.hpp"
#include "boot_auth.hpp"
#include "kernel_loader.hpp"
#include "m17/boot_manager.cpp"
#include "m18/runtime.hpp"

int wmain(int argc, wchar_t **argv)
try
{
    wstring_view selected = argc > 1 ? argv[1] : L"all";
    if (selected == L"--vm-state") return testHypervisorDiagnostics();
    if (selected == L"--xbox")
        return xbox::runProfile(argc, argv);
    string mode;
    for (auto ch : selected)
    {
        if (ch > 127) return 2;
        mode.push_back(static_cast<char>(ch));
    }
    if (mode == "net-bounds")
        return netBounds();
    if (mode == "virtqueue")
        return testVirtqueue();
    if (mode == "linux7" || mode == "linux7-test" || mode == "linux7-preview")
        return smpBoot(mode == "linux7", true, mode == "linux7-preview");
    if (mode == "linux8" || mode == "shell")
        return smpBoot(mode == "shell");
    if (mode == "linux" || mode == "linux-show" || mode == "linux-preview")
        return linuxBoot(mode != "linux", mode == "linux-preview");
    if (mode == "reject")
    {
        UINT64 ignored{};
        return bootOnce(ignored, false, true);
    }
    if (mode == "boot" || mode == "show" || mode == "all")
    {
        auto result = boot(mode == "show");
        if (result || mode != "all")
            return result;
    }
    if (mode == "long64" || mode == "protect" || mode == "smp" || mode == "devices" || mode == "watchdog" ||
        mode == "apic" || mode == "eight" || mode == "paging" || mode == "displaydisk")
        return milestone(mode);
    if (mode == "diagnostics")
        return testHypervisorDiagnostics();
    if ((mode=="m21-stream" || mode=="m21-test") && argc<=3) {
        wstring_view size=argc==3?argv[2]:L"4";
        unsigned gib=size==L"4"?4:size==L"8"?8:size==L"16"?16:0;
        if(!gib) return 2;
        return m18::start(mode=="m21-test",true,true,gib);
    }
    if (mode=="m20-stream" && argc==2) return m18::start(false,true,true);
    if (mode=="m20-test" && argc==2) return m18::start(true,true,true);
    if (mode=="m19-stream" && argc==2) return m18::start(false,true);
    if (mode=="m19-test" && argc==2) {m19::negativeTests(); return m18::start(true,true);}
    if (mode == "m18-stream" && argc == 2) return m18::start(false);
    if (mode == "m18-test" && argc == 2) return m18::start(true);
    if (mode == "m17-integration" && argc == 3) return m17::Manager{}.run(argv[2], true);
    if (mode == "m17-test" && argc==2) return m17::Manager{}.run(nullptr);
    if (mode == "m17" && argc<=3) return m17::Manager{}.run(argc==3?argv[2]:L"build/recovery.ntfs");
    if (mode == "xbox-boot-test" && argc == 2)
        return boot_probe::run();
    if (mode == "xbox-boot" && (argc<=3 || (argc==5 && wstring_view(argv[3])==L"--public-key")))
    {
        if (int rc = boot_probe::run())
            return rc;
        m17::Trace trace;
        auto result = inspectXboxRecovery(argc>=3 ? argv[2] : L"build/recovery.ntfs",trace,XboxProvider{},
                                   argc==5 ? argv[4] : nullptr);
        if (result.state == RecoveryState::StagingVerified)
        {
            xvd::PublicKey key;
            if (provisionXvdKey(argc>=3 ? argv[2] : L"build/recovery.ntfs", trace, key))
            {
                trace.log("[PASS] XVD public key extracted from recovery volume");
                const BYTE *kernel = nullptr;
                size_t size = 0;
                if (loadKernel(argc>=3 ? argv[2] : L"build/recovery.ntfs", kernel, size))
                {
                    if (authenticateKernel(key, trace, kernel, size))
                    {
                        Machine64 vm;
                        if (executeKernel(vm, kernel, size, trace))
                        {
                            trace.log("[PASS] Xbox OS kernel executing on all 8 VPs");
                        }
                    }
                }
            }
        }
        return result.exitCode();
    }
    if (mode == "scheduler" || mode == "all")
    {
        auto n = detect();
        auto ref = run(1, 1, 16387);
        require(ref == run(3, 2, 16387));
        require(ref == run(n, 8, 16387));
    }
    if (mode == "gpu" || mode == "all")
        gpu();
    if (mode == "storage" || mode == "all")
        storage();
    if (mode == "all")
        for (auto test : {"long64", "protect", "smp", "devices", "watchdog", "apic", "eight", "paging", "displaydisk"})
            if (auto rc = milestone(test))
                return rc;
    if (mode == "guest" || mode == "all")
        return guest();
    return mode == "scheduler" || mode == "gpu" || mode == "storage" ? 0 : 2;
}
catch (HRESULT hr)
{
    cerr << "Failure 0x" << hex << hr << endl;
    return 1;
}