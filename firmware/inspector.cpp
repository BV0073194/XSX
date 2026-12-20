#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <algorithm>
#include <atomic>
// bcrypt.h depends on Windows SDK types.
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
extern "C" unsigned xsx_xvd_tree(const BYTE *, size_t,
                                 int (*)(const BYTE *, BYTE *), unsigned *);
struct Item {
  std::wstring name;
  unsigned long long size = 0;
  unsigned result = 100, pages = 0;
};
std::vector<Item> files;
std::wstring folder;
std::atomic<unsigned> nextFile, finished, passed;
std::atomic<unsigned long long> pagesDone;
SRWLOCK guard = SRWLOCK_INIT;
HWND window;
HANDLE serial = INVALID_HANDLE_VALUE;
bool batch;
const wchar_t *state(unsigned n) {
  switch (n) {
  case 0:
    return L"Matched";
  case 1:
    return L"Length";
  case 2:
    return L"Unsupported";
  case 3:
    return L"Layout";
  case 4:
    return L"SHA error";
  case 5:
    return L"Root error";
  case 6:
    return L"Node error";
  case 7:
    return L"Data error";
  case 100:
    return L"Queued";
  case 101:
    return L"Reading";
  default:
    return L"I/O error";
  }
}
void report(const std::wstring &line) {
  char text[2048];
  int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, text, sizeof(text),
                              nullptr, nullptr);
  if (n <= 1)
    return;
  DWORD sent;
  if (serial != INVALID_HANDLE_VALUE)
    WriteFile(serial, text, n - 1, &sent, nullptr);
  if (batch)
    fwrite(text, 1, n - 1, stdout);
}
int hashPage(const BYTE *data, BYTE *out) {
  return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                    const_cast<BYTE *>(data), 4096, out, 32) == 0;
}
unsigned inspect(const Item &item, unsigned &pages) {
  auto path = folder + L"\\" + item.name;
  HANDLE file =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                  OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return 102;
  LARGE_INTEGER bytes{};
  unsigned status = 102;
  if (GetFileSizeEx(file, &bytes) && bytes.QuadPart > 0 &&
      static_cast<unsigned long long>(bytes.QuadPart) == item.size) {
    HANDLE mapping =
        CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (mapping) {
      auto ptr = (const BYTE *)MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
      if (ptr) {
        status = xsx_xvd_tree(ptr, item.size, hashPage, &pages);
        UnmapViewOfFile(ptr);
      }
      CloseHandle(mapping);
    }
  }
  CloseHandle(file);
  return status;
}
void worker() {
  for (;;) {
    unsigned index = nextFile++;
    if (index >= files.size())
      return;
    Item &f = files[index];
    AcquireSRWLockExclusive(&guard);
    f.result = 101;
    ReleaseSRWLockExclusive(&guard);
    unsigned pages = 0;
    unsigned rc = inspect(f, pages);
    AcquireSRWLockExclusive(&guard);
    f.pages = pages;
    f.result = rc;
    if (!rc) {
      passed++;
      pagesDone += pages;
    }
    report(f.name + L"\t" + std::to_wstring(f.size) + L"\t" + state(rc) +
           L"\t" + std::to_wstring(pages) + L"\r\n");
    if (++finished == files.size())
      report(L"COMPLETE " + std::to_wstring(passed) + L"/" +
             std::to_wstring(finished) + L" pages=" +
             std::to_wstring(pagesDone) + L"\r\n");
    ReleaseSRWLockExclusive(&guard);
  }
}
void scan() {
  std::vector<std::thread> threads;
  for (int i = 0; i < 4; i++)
    threads.emplace_back(worker);
  for (auto &t : threads)
    t.join();
}
bool listFiles() {
  WIN32_FIND_DATAW data{};
  HANDLE h = FindFirstFileW((folder + L"\\*.xvd").c_str(), &data);
  if (h == INVALID_HANDLE_VALUE)
    return false;
  do {
    if (!(data.dwFileAttributes &
          (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
      files.push_back(
          {data.cFileName,
           (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) |
               data.nFileSizeLow});
  } while (FindNextFileW(h, &data));
  bool ok = GetLastError() == ERROR_NO_MORE_FILES;
  FindClose(h);
  std::sort(files.begin(), files.end(), [](auto &a, auto &b) {
    return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
  });
  return ok && !files.empty();
}
#ifdef BATCH
int wmain(int argc, wchar_t **argv) {
  if (argc != 2)
    return 2;
  batch = true;
  folder = argv[1];
  if (!listFiles())
    return 3;
  scan();
  return passed == 46 && files.size() == 46 ? 0 : 1;
}
#else
#include "inspector_ui.hpp"
#endif
