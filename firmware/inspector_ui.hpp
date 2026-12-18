// Win32/GDI only, including the PE installation without the desktop shell.
constexpr COLORREF bg = RGB(11, 19, 31), panel = RGB(20, 33, 50),
                   ink = RGB(239, 246, 255), muted = RGB(160, 184, 205),
                   green = RGB(104, 231, 190), amber = RGB(255, 193, 95),
                   red = RGB(255, 141, 131);
HFONT regular, bold, heading, small;
unsigned page = 0;
void box(HDC dc, int x, int y, int w, int h, COLORREF c) {
  RECT r{x, y, x + w, y + h};
  SetDCBrushColor(dc, c);
  FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
void label(HDC dc, int x, int y, int w, const std::wstring &s, HFONT font,
           COLORREF c, bool right = false) {
  SelectObject(dc, font);
  SetTextColor(dc, c);
  RECT r{x, y, x + w, y + 42};
  DrawTextW(dc, s.c_str(), -1, &r,
            DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS |
                (right ? DT_RIGHT : DT_LEFT));
}
std::wstring formatNumber(unsigned long long value) {
  auto s = std::to_wstring(value);
  for (int i = (int)s.size() - 3; i > 0; i -= 3)
    s.insert(i, L",");
  return s;
}
void paint(HWND hwnd) {
  PAINTSTRUCT ps;
  HDC screen = BeginPaint(hwnd, &ps), dc = CreateCompatibleDC(screen);
  auto bmp = CreateCompatibleBitmap(screen, 1280, 800);
  auto old = SelectObject(dc, bmp);
  SetBkMode(dc, TRANSPARENT);
  box(dc, 0, 0, 1280, 800, bg);
  std::vector<Item> snapshot;
  AcquireSRWLockShared(&guard);
  snapshot = files;
  unsigned done = finished, ok = passed;
  auto pages = pagesDone.load();
  ReleaseSRWLockShared(&guard);
  unsigned total = (unsigned)snapshot.size();
  bool complete = done == total;
  auto status = complete ? (ok == total && total == 46 ? green : amber) : ink;
  box(dc, 32, 26, 5, 58, green);
  label(dc, 52, 21, 650, L"Xbox recovery inspector", heading, ink);
  label(dc, 54, 65, 755,
        L"XSX-VM    /    M14      +      Windows PE      +      " + folder,
        regular, muted);
  label(dc, 740, 23, 504,
        complete ? (ok == 46 && total == 46 ? L"All 46 hash trees matched"
                                            : L"Review scan results")
                 : L"Checking stored pages",
        bold, status, true);
  label(dc, 740, 59, 504,
        formatNumber(done) + L" of " + formatNumber(total) +
            L" files     /     " + formatNumber(pages) +
            L" data pages verified",
        regular, muted, true);
  box(dc, 32, 101, 1216, 4, panel);
  box(dc, 32, 101, 1216 * done / total, 4, green);
  for (int col = 0; col < 2; col++) {
    int x = 32 + col * 618;
    box(dc, x, 121, 598, 591, panel);
    label(dc, x + 16, 130, 260, L"CONTAINER", small, muted);
    label(dc, x + 251, 130, 95, L"MiB", small, muted, true);
    label(dc, x + 355, 130, 94, L"PAGES", small, muted, true);
    label(dc, x + 480, 130, 116, L"HASH TREE", small, muted);
    for (int i = 0; i < 23; i++) {
      unsigned index = page * 46 + col * 23 + i;
      if (index >= total)
        break;
      auto &f = snapshot[index];
      int y = 155 + i * 24;
      if (i % 2 == 0)
        box(dc, x + 1, y, 596, 24, RGB(25, 41, 61));
      wchar_t size[40];
      swprintf_s(size, L"%.2f", f.size / 1048576.0);
      label(dc, x + 16, y + 2, 235, f.name, regular, ink);
      label(dc, x + 251, y + 2, 95, size, regular, muted, true);
      label(dc, x + 354, y + 2, 95, f.pages ? formatNumber(f.pages) : L"-",
            regular, muted, true);
      auto c = f.result == 0                      ? green
               : f.result == 100                  ? muted
               : f.result == 101 || f.result == 2 ? amber
                                                  : red;
      box(dc, x + 465, y + 9, 6, 6, c);
      label(dc, x + 480, y + 2, 114, state(f.result), regular, c);
    }
  }
  label(dc, 32, 728, 1000,
        L"Integrity only     /     Publisher signatures unchecked     /     No "
        L"Xbox code executed",
        regular, amber);
  label(
      dc, 32, 760, 1080,
      L"SHA-256 over stored pages     +     Disk changes discarded at shutdown",
      regular, muted);
  label(dc, 930, 757, 318,
        complete ? L"Esc   Return to prompt" : L"Scan in progress", regular,
        ink, true);
  if (total > 46)
    label(dc, 930, 727, 318,
          L"PgUp / PgDn     " + formatNumber(page + 1) + L" of " +
              formatNumber((total + 45) / 46),
          regular, ink, true);
  RECT client;
  GetClientRect(hwnd, &client);
  StretchBlt(screen, 0, 0, client.right, client.bottom, dc, 0, 0, 1280, 800,
             SRCCOPY);
  SelectObject(dc, old);
  DeleteObject(bmp);
  DeleteDC(dc);
  EndPaint(hwnd, &ps);
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  static unsigned last = ~0u;
  switch (m) {
  case WM_TIMER:
    if (last != finished) {
      last = finished;
      InvalidateRect(h, nullptr, FALSE);
    }
    return 0;
  case WM_PAINT:
    paint(h);
    return 0;
  case WM_KEYDOWN:
    if (w == VK_NEXT && (page + 1) * 46 < files.size())
      page++;
    if (w == VK_PRIOR && page)
      page--;
    if (w == VK_ESCAPE)
      PostMessageW(h, WM_CLOSE, 0, 0);
    InvalidateRect(h, nullptr, FALSE);
    return 0;
  case WM_CLOSE:
    if (finished == files.size())
      DestroyWindow(h);
    return 0;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
  folder = args;
  if (!listFiles()) {
    MessageBoxW(nullptr, L"No readable XVD directory.", L"XSX-VM", MB_OK);
    return 1;
  }
  serial = CreateFileW(L"COM1", GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                       nullptr);
  auto font = [](int size, int weight) {
    return CreateFontW(-size, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                       ANTIALIASED_QUALITY, 0, L"Segoe UI");
  };
  regular = font(16, 400);
  small = font(14, 600);
  bold = font(24, 600);
  heading = font(34, 600);
  WNDCLASSW wc{};
  wc.lpfnWndProc = proc;
  wc.hInstance = instance;
  wc.lpszClassName = L"XSXInspector";
  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  if (!RegisterClassW(&wc))
    return 2;
  window = CreateWindowExW(
      WS_EX_TOPMOST, wc.lpszClassName, L"XSX-VM  /  Recovery inspector",
      WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
      GetSystemMetrics(SM_CYSCREEN), nullptr, nullptr, instance, nullptr);
  if (!window)
    return 3;
  UpdateWindow(window);
  SetTimer(window, 1, 300, nullptr);
  std::thread task(scan);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  task.join();
  if (serial != INVALID_HANDLE_VALUE)
    CloseHandle(serial);
  return 0;
}
