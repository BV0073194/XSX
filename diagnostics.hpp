#pragma once
// Hypervisor Diagnostics Layer — C++23
// Debugging and verification for WHP guest execution.
// Captures vCPU state, memory maps, instruction traces, and exception records.

#include <span>
#include <format>
#include <source_location>
#include <functional>
#include <deque>
#include <iomanip>

// ---------------------------------------------------------------------------
// ExceptionRecord — serialisable snapshot of a WHP exception or triple-fault.
// ---------------------------------------------------------------------------
struct ExceptionRecord
{
    unsigned        cpu{};
    UINT64          rip{};
    UINT64          rflags{};
    UINT64          cr0{}, cr2{}, cr3{}, cr4{}, efer{};
    WHV_RUN_VP_EXIT_REASON reason{};
    WHV_VP_EXCEPTION_CONTEXT vp{};      // valid when reason == Exception
    WHV_MEMORY_ACCESS_CONTEXT mem{};     // valid when reason == MemoryAccess
    WHV_X64_IO_PORT_ACCESS_CONTEXT io{}; // valid when reason == X64IoPortAccess
    UINT64          regs[16]{};          // rax, rbx, rcx, rdx, rdi, rsi, r8..r15
    UINT64          rsp{}, rbp{};
    UINT64          timestamp{};

    void log(std::ostream &os) const;
};

// ---------------------------------------------------------------------------
// HypervisorDiagnostics — wraps a Machine64 and provides introspection.
// ---------------------------------------------------------------------------
class HypervisorDiagnostics
{
public:
    // Trace mode flags (exception type bitmap for WHvSetPartitionProperty)
    enum TraceFlags : UINT64
    {
        TraceNone    = 0,
        TraceSinglestep = 1ULL << 1,   // #DB
        TraceBreakpoints = 1ULL << 3,  // #BP
        TraceUD        = 1ULL << 6,    // #UD
        TraceGP        = 1ULL << 13,   // #GP
        TracePF        = 1ULL << 14,   // #PF
        TraceAll       = TraceSinglestep | TraceBreakpoints | TraceUD | TraceGP | TracePF,
    };

    explicit HypervisorDiagnostics(Machine64 &vm) noexcept
        : vm_(vm)
    {}

    // -----------------------------------------------------------------------
    // GetVmState — capture a full snapshot of vCPU state for the given CPU.
    // Returns an ExceptionRecord if the vCPU exited due to an exception or
    // unrecoverable event; otherwise returns std::nullopt.
    // -----------------------------------------------------------------------
    [[nodiscard]] std::optional<ExceptionRecord>
    GetVmState(unsigned cpu,
               const WHV_RUN_VP_EXIT_CONTEXT *event = nullptr,
               bool traceInstructions = false);

    // -----------------------------------------------------------------------
    // LogException — print a human-readable record of a captured exception.
    // -----------------------------------------------------------------------
    void LogException(const ExceptionRecord *record,
                      std::ostream &os = std::cout) const;

    // -----------------------------------------------------------------------
    // Instruction trace access.
    // -----------------------------------------------------------------------
    [[nodiscard]] const std::deque<std::pair<UINT64, UINT64>>&
    TraceLog() const noexcept { return trace_; }

    [[nodiscard]] std::span<const Machine64::Region>
    GuestRegions() const noexcept { return vm_.regions; }

    // -----------------------------------------------------------------------
    // Read guest physical memory. Returns a pointer into the shared RAM.
    // -----------------------------------------------------------------------
    [[nodiscard]] const void *
    ReadGuestMemory(UINT64 gpa, size_t size) const
    {
        if (gpa + size > vm_.ram_size)
            return nullptr;
        return vm_.ram + gpa;
    }

    // -----------------------------------------------------------------------
    // Dump a single instruction via the WHP instruction emulator (if the
    // exit context contains instruction bytes).
    // -----------------------------------------------------------------------
    void DumpInstruction(std::ostream &os,
                         const WHV_RUN_VP_EXIT_CONTEXT &ctx) const;

private:
    Machine64 &vm_;
    std::deque<std::pair<UINT64, UINT64>> trace_;  // {rip, count}

    void recordTrace_(UINT64 rip);
    void fillExceptionRecord_(ExceptionRecord &rec,
                              unsigned cpu,
                              const WHV_RUN_VP_EXIT_CONTEXT &event);
};

// ---------------------------------------------------------------------------
// Implementation
// ---------------------------------------------------------------------------

void ExceptionRecord::log(std::ostream &os) const
{
    os << std::hex << std::showbase
       << "[cpu=" << cpu
       << " reason=";
    switch (reason)
    {
    case WHvRunVpExitReasonNone:               os << "None"; break;
    case WHvRunVpExitReasonMemoryAccess:       os << "MemoryAccess"; break;
    case WHvRunVpExitReasonX64IoPortAccess:    os << "IoPortAccess"; break;
    case WHvRunVpExitReasonUnrecoverableException: os << "Unrecoverable"; break;
    case WHvRunVpExitReasonException:          os << "Exception"; break;
    default:                                   os << static_cast<int>(reason); break;
    }
    os << " type=0x" << static_cast<int>(vp.ExceptionType)
       << " errorCode=0x" << vp.ErrorCode
       << " rip=0x" << rip
       << " rflags=0x" << rflags
       << " rax=0x" << regs[0] << " rbx=0x" << regs[1]
       << " rcx=0x" << regs[2] << " rdx=0x" << regs[3]
       << " rdi=0x" << regs[4] << " rsi=0x" << regs[5]
       << " rsp=0x" << rsp << " rbp=0x" << rbp;
    for (int i = 0; i < 8; ++i)
        os << " r" << (8 + i) << "=0x" << regs[6 + i];
    os << " cr0=0x" << cr0 << " cr2=0x" << cr2
       << " cr3=0x" << cr3 << " cr4=0x" << cr4
       << " efer=0x" << efer;
    if (reason == WHvRunVpExitReasonMemoryAccess)
        os << " gpa=0x" << mem.Gpa;
    if (reason == WHvRunVpExitReasonX64IoPortAccess)
        os << " port=0x" << io.PortNumber;
    os << " timestamp=" << std::dec << timestamp
       << std::endl;
}

void HypervisorDiagnostics::recordTrace_(UINT64 rip)
{
    if (!trace_.empty() && trace_.back().first == rip)
    {
        ++trace_.back().second;
        return;
    }
    if (trace_.size() >= 1'000'000)
        trace_.pop_front();
    trace_.emplace_back(rip, 1);
}

void HypervisorDiagnostics::fillExceptionRecord_(ExceptionRecord &rec,
                                                  unsigned cpu,
                                                  const WHV_RUN_VP_EXIT_CONTEXT &event)
{
    rec.cpu       = cpu;
    rec.reason    = event.ExitReason;
    rec.timestamp = GetTickCount64();
    rec.rip       = event.VpContext.Rip;
    rec.rflags    = event.VpContext.Rflags;

    if (event.ExitReason == WHvRunVpExitReasonException)
    {
        rec.vp = event.VpException;
    }
    else if (event.ExitReason == WHvRunVpExitReasonUnrecoverableException)
    {
        // No extra info for unrecoverable; vp fields stay zeroed.
    }
    else if (event.ExitReason == WHvRunVpExitReasonMemoryAccess)
    {
        rec.mem = event.MemoryAccess;
    }
    else if (event.ExitReason == WHvRunVpExitReasonX64IoPortAccess)
    {
        rec.io = event.IoPortAccess;
    }

    // Read vCPU registers from WHP.
    static constexpr WHV_REGISTER_NAME regNames[] = {
        WHvX64RegisterRax, WHvX64RegisterRbx, WHvX64RegisterRcx, WHvX64RegisterRdx,
        WHvX64RegisterRdi, WHvX64RegisterRsi, WHvX64RegisterR8,  WHvX64RegisterR9,
        WHvX64RegisterR10, WHvX64RegisterR11, WHvX64RegisterR12, WHvX64RegisterR13,
        WHvX64RegisterR14, WHvX64RegisterR15, WHvX64RegisterRsp, WHvX64RegisterRbp,
        WHvX64RegisterCr0, WHvX64RegisterCr2, WHvX64RegisterCr3, WHvX64RegisterCr4,
        WHvX64RegisterEfer,
    };
    static constexpr unsigned nRegs = sizeof(regNames) / sizeof(regNames[0]);
    WHV_REGISTER_VALUE vals[nRegs]{};
    check(WHvGetVirtualProcessorRegisters(vm_.h, cpu, regNames, nRegs, vals));

    for (int i = 0; i < 6; ++i)
        rec.regs[i] = vals[i].Reg64;
    for (int i = 0; i < 8; ++i)
        rec.regs[6 + i] = vals[6 + i].Reg64;
    rec.rsp = vals[14].Reg64;
    rec.rbp = vals[15].Reg64;
    rec.cr0 = vals[16].Reg64;
    rec.cr2 = vals[17].Reg64;
    rec.cr3 = vals[18].Reg64;
    rec.cr4 = vals[19].Reg64;
    rec.efer = vals[20].Reg64;

    // Override rip/rflags from the exit context (more current than registers).
    rec.rip    = event.VpContext.Rip;
    rec.rflags = event.VpContext.Rflags;
}

std::optional<ExceptionRecord>
HypervisorDiagnostics::GetVmState(unsigned cpu,
                                   const WHV_RUN_VP_EXIT_CONTEXT *event,
                                   bool traceInstructions)
{
    if (cpu >= vm_.created)
        return std::nullopt;

    if (event == nullptr)
        return std::nullopt;          // No event to capture; caller must provide one.

    if (traceInstructions)
        recordTrace_(event->VpContext.Rip);

    // Only produce a record for exception/error exits.
    if (event->ExitReason != WHvRunVpExitReasonException &&
        event->ExitReason != WHvRunVpExitReasonUnrecoverableException &&
        event->ExitReason != WHvRunVpExitReasonMemoryAccess &&
        event->ExitReason != WHvRunVpExitReasonX64IoPortAccess)
        return std::nullopt;

    ExceptionRecord rec{};
    fillExceptionRecord_(rec, cpu, *event);
    return rec;
}

void HypervisorDiagnostics::LogException(const ExceptionRecord *record,
                                          std::ostream &os) const
{
    if (record == nullptr)
    {
        os << "[HypervisorDiagnostics] LogException: null record." << std::endl;
        return;
    }

    static constexpr const char *excNames[] = {
        "#DE", "#DB", "NMI", "#BP", "#OF", "#BR", "#UD", "#NM",
        "#DF", "9",   "#TS", "#NP", "#SS", "#GP", "#PF", "15",
        "#MF", "#AC", "#MC", "#XM", "#VE", "#CP", "22",   "23",
        "24",  "25",  "26",  "27",  "#HV", "#VC", "#SX", "31"
    };

    os << std::hex << std::showbase
       << "\n=== Exception Record ===\n"
       << "  CPU          = " << std::dec << record->cpu << "\n"
       << "  Timestamp    = " << record->timestamp << " ms\n"
       << "  Exit Reason  = 0x" << std::hex << static_cast<UINT32>(record->reason);
    switch (record->reason)
    {
    case WHvRunVpExitReasonException:
    {
        auto vec = record->vp.ExceptionType;
        os << " (Exception)\n  Vector       = 0x" << static_cast<int>(vec);
        if (vec < 32)
            os << " (" << excNames[vec] << ")";
        os << "\n  Error Code   = 0x" << record->vp.ErrorCode;
        os << "\n  ExceptionInfo.Valid    = " << (record->vp.ExceptionInfo.AsUINT32 & 1);
        os << "\n  ExceptionInfo.Software = " << ((record->vp.ExceptionInfo.AsUINT32 >> 1) & 1);
        if (vec == 14) // #PF
        {
            os << "\n  Page-Fault Details:";
            os << "  P="  << ((record->vp.ErrorCode >> 0) & 1);
            os << " W="  << ((record->vp.ErrorCode >> 1) & 1);
            os << " U="  << ((record->vp.ErrorCode >> 2) & 1);
            os << " R="  << ((record->vp.ErrorCode >> 3) & 1);
            os << " I="  << ((record->vp.ErrorCode >> 4) & 1);
            os << " PK=" << ((record->vp.ErrorCode >> 5) & 1);
            os << " CR2=0x" << record->cr2;
        }
        break;
    }
    case WHvRunVpExitReasonUnrecoverableException:
        os << " (Unrecoverable / Triple Fault)";
        break;
    case WHvRunVpExitReasonMemoryAccess:
        os << " (Memory Access)\n  GPA          = 0x" << record->mem.Gpa
           << "\n  GVA          = 0x" << record->mem.Gva
           << "\n  AccessType   = " << record->mem.AccessInfo.AccessType
           << "\n  Unmapped     = " << record->mem.AccessInfo.GpaUnmapped
           << "\n  GvaValid     = " << record->mem.AccessInfo.GvaValid;
        break;
    case WHvRunVpExitReasonX64IoPortAccess:
        os << " (I/O Port)\n  Port         = 0x" << std::hex << record->io.PortNumber
           << "\n  Data         = 0x" << record->io.Rax
           << "\n  Size         = " << std::dec << record->io.AccessInfo.AccessSize
           << "\n  Direction    = " << (record->io.AccessInfo.IsWrite ? "Write" : "Read");
        break;
    default:
        break;
    }

    os << std::hex << std::showbase
       << "\n\n  --- Register State ---\n"
       << "  RIP          = 0x" << record->rip
       << "\n  RFLAGS       = 0x" << record->rflags
       << "\n  RAX          = 0x" << record->regs[0]
       << "\n  RBX          = 0x" << record->regs[1]
       << "\n  RCX          = 0x" << record->regs[2]
       << "\n  RDX          = 0x" << record->regs[3]
       << "\n  RDI          = 0x" << record->regs[4]
       << "\n  RSI          = 0x" << record->regs[5]
       << "\n  R8           = 0x" << record->regs[6]
       << "\n  R9           = 0x" << record->regs[7]
       << "\n  R10          = 0x" << record->regs[8]
       << "\n  R11          = 0x" << record->regs[9]
       << "\n  R12          = 0x" << record->regs[10]
       << "\n  R13          = 0x" << record->regs[11]
       << "\n  R14          = 0x" << record->regs[12]
       << "\n  R15          = 0x" << record->regs[13]
       << "\n  RSP          = 0x" << record->rsp
       << "\n  RBP          = 0x" << record->rbp
       << "\n  CR0          = 0x" << record->cr0
       << "\n  CR2          = 0x" << record->cr2
       << "\n  CR3          = 0x" << record->cr3
       << "\n  CR4          = 0x" << record->cr4
       << "\n  EFER         = 0x" << record->efer;

    // Decode CR0 bits.
    os << "\n\n  --- CR0 Decode ---\n";
    os << "  PE="  << ((record->cr0 >> 0) & 1)
       << " MP="  << ((record->cr0 >> 1) & 1)
       << " EM="  << ((record->cr0 >> 2) & 1)
       << " TS="  << ((record->cr0 >> 3) & 1)
       << " ET="  << ((record->cr0 >> 4) & 1)
       << " NE="  << ((record->cr0 >> 5) & 1)
       << " WP="  << ((record->cr0 >> 16) & 1)
       << " AM="  << ((record->cr0 >> 18) & 1)
       << " NW="  << ((record->cr0 >> 29) & 1)
       << " CD="  << ((record->cr0 >> 30) & 1)
       << " PG="  << ((record->cr0 >> 31) & 1);

    // Dump mapped guest memory regions.
    os << "\n\n  --- Guest Memory Regions ---\n";
    for (const auto &r : vm_.regions)
    {
        os << "  GPA [0x" << r.base << ", 0x" << r.base + r.bytes
           << ") flags=" << r.flags << "\n";
    }

    // Dump instruction trace (last 16 unique addresses).
    os << "\n  --- Instruction Trace (last 16) ---\n";
    size_t start = trace_.size() > 16 ? trace_.size() - 16 : 0;
    for (size_t i = start; i < trace_.size(); ++i)
    {
        auto [rip, cnt] = trace_[i];
        os << "  0x" << rip;
        if (cnt > 1)
            os << " (x" << cnt << ")";
        os << "\n";
    }
    os << "  ===========================\n" << std::dec << std::endl;
}

void HypervisorDiagnostics::DumpInstruction(std::ostream &os,
                                             const WHV_RUN_VP_EXIT_CONTEXT &ctx) const
{
    if (ctx.ExitReason == WHvRunVpExitReasonNone)
        return;

    os << std::hex << std::showbase
       << "RIP=0x" << ctx.VpContext.Rip
       << " CS=0x" << ctx.VpContext.Cs.Selector
       << " (" << std::dec << static_cast<int>(ctx.VpContext.InstructionLength) << " bytes)";

    // Note: WHV_VP_EXIT_CONTEXT does NOT have an Instructions[] array.
    // Instruction bytes are only available in the per-exit-type sub-contexts
    // (MemoryAccess.InstructionBytes, IoPortAccess.InstructionBytes, etc.)
    os << std::endl;
}

// ===========================================================================
// Test function — exercises the diagnostics layer on a minimal guest.
// ===========================================================================
inline int testHypervisorDiagnostics()
{
    BOOL present{};
    check(WHvGetCapability(WHvCapabilityCodeHypervisorPresent, &present, sizeof present, nullptr));
    if (!present)
        return 77;

    // --- Test 1: exception capture with #UD ---
    {
        Machine64 vm;
        vm.init(1, false, false,
                HypervisorDiagnostics::TraceUD); // intercept #UD only

        // mov eax, 42; inc eax; ud2
        constexpr BYTE guest[] = {0xb8, 42, 0, 0, 0,  0xff, 0xc0,  0x0f, 0x0b};
        memcpy(vm.ram + 0x5000, guest, sizeof guest);

        HypervisorDiagnostics diag(vm);
        auto x = vm.step(0);
        auto rec = diag.GetVmState(0, &x, true);
        require(rec.has_value());
        require(rec->reason == WHvRunVpExitReasonException);
        require(rec->vp.ExceptionType == 6); // #UD
        require(rec->regs[0] == 43); // RAX = 43 after inc
        std::cout << "Test 1 passed: #UD captured at RIP=0x" << std::hex << rec->rip << std::dec << std::endl;
    }

    // --- Test 2: triple-fault (unrecoverable) ---
    {
        Machine64 vm;
        vm.init(1, false, false, 0); // no exception exits -> triple fault on ud2

        constexpr BYTE guest[] = {0xb8, 42, 0, 0, 0,  0x0f, 0x0b};
        memcpy(vm.ram + 0x5000, guest, sizeof guest);

        HypervisorDiagnostics diag(vm);
        auto x = vm.step(0);
        auto rec = diag.GetVmState(0, &x);
        require(rec.has_value());
        require(rec->reason == WHvRunVpExitReasonUnrecoverableException);
        require(rec->regs[0] == 42);
        std::cout << "Test 2 passed: triple-fault captured." << std::endl;
    }

    // --- Test 3: single-step trace (#DB) ---
    // The WHP hypervisor intercepts #DB via the exception exit. The guest
    // doesn't need an IDT handler — the host captures the #DB and can
    // inspect the vCPU state. The guest will triple-fault on the next
    // instruction, but we've already captured the #DB.
    {
        Machine64 vm;
        vm.init(1, false, false,
                HypervisorDiagnostics::TraceSinglestep); // intercept #DB

        // Guest code: mov eax, 10; nop; hlt
        constexpr BYTE guest[] = {0xb8, 10, 0, 0, 0,  0x90,  0xf4};
        memcpy(vm.ram + 0x5000, guest, sizeof guest);

        // Set TF in RFLAGS
        WHV_REGISTER_NAME flagName = WHvX64RegisterRflags;
        WHV_REGISTER_VALUE tf{};
        tf.Reg64 = 0x102; // IF=0, TF=1
        check(WHvSetVirtualProcessorRegisters(vm.h, 0, &flagName, 1, &tf));

        HypervisorDiagnostics diag(vm);
        auto x = vm.step(0);
        auto rec = diag.GetVmState(0, &x, true);
        require(rec.has_value());
        require(rec->reason == WHvRunVpExitReasonException);
        require(rec->vp.ExceptionType == 1); // #DB
        require(rec->regs[0] == 10); // RAX = 10 after mov eax, 10
        std::cout << "Test 3 passed: #DB captured at RIP=0x" << std::hex << rec->rip << std::dec << std::endl;
    }

    std::cout << "All HypervisorDiagnostics tests passed." << std::endl;
    return 0;
}