#pragma once
// Ring-buffered early boot diagnostics. Works before heap/MMU setup.
// Supports headless log dump and graphical view via the boot monitor.
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace m17
{
    struct Trace
    {
        static constexpr size_t kMaxEntries = 256;
        struct Entry
        {
            uint32_t seq;
            uint32_t level;    // 0=INFO, 1=WARN, 2=FAIL, 3=WAIT
            uint32_t ts;       // timestamp
            char msg[128];
        };
        Entry entries[kMaxEntries];
        uint32_t head;
        uint32_t count;

        Trace() : head(0), count(0) {}

        void log(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            vsnprintf(entries[head].msg, sizeof(entries[head].msg), fmt, args);
            va_end(args);
            entries[head].ts = GetTickCount();
            puts(entries[head].msg);
            fflush(stdout);
            entries[head].seq = count;
            entries[head].level = 0;
            head = (head + 1) % kMaxEntries;
            if (count < kMaxEntries) count++;
        }

        void logWarn(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            vsnprintf(entries[head].msg, sizeof(entries[head].msg), fmt, args);
            va_end(args);
            entries[head].ts = GetTickCount();
            puts(entries[head].msg);
            fflush(stdout);
            entries[head].seq = count;
            entries[head].level = 1;
            head = (head + 1) % kMaxEntries;
            if (count < kMaxEntries) count++;
        }

        void logFail(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            vsnprintf(entries[head].msg, sizeof(entries[head].msg), fmt, args);
            va_end(args);
            entries[head].ts = GetTickCount();
            puts(entries[head].msg);
            fflush(stdout);
            entries[head].seq = count;
            entries[head].level = 2;
            head = (head + 1) % kMaxEntries;
            if (count < kMaxEntries) count++;
        }

        void logWait(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);
            vsnprintf(entries[head].msg, sizeof(entries[head].msg), fmt, args);
            va_end(args);
            entries[head].ts = GetTickCount();
            puts(entries[head].msg);
            fflush(stdout);
            entries[head].seq = count;
            entries[head].level = 3;
            head = (head + 1) % kMaxEntries;
            if (count < kMaxEntries) count++;
        }

        void dump()
        {
            for (uint32_t i = 0; i < count; i++)
            {
                const auto &e = entries[(head - count + i + kMaxEntries) % kMaxEntries];
                const char *prefix = e.level == 2 ? "[FAIL] " : e.level == 3 ? "[WAIT] " : e.level == 1 ? "[WARN] " : "[INFO] ";
                printf("%s%s\n", prefix, e.msg);
            }
        }
    };
}