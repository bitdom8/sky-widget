// main.cpp — Windows: masaüstü simgelerinin arkasında çalışan şeffaf gökyüzü widget'ı
// (WebView2 + DirectComposition). Sağ alt tepsi simgesi → Şehir Ayarla / Çıkış
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <dcomp.h>
#include <string>
#include "WebView2.h"

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dcomp.lib")
#endif

static const UINT WM_TRAY = WM_APP + 1;
static UINT g_msgTaskbarCreated = 0;

static HWND g_hwnd = nullptr;          // Görsel widget penceresi (masaüstü simgelerinin arkasında)
static HWND g_trayHwnd = nullptr;      // Tepsi simgesi ve zamanlayıcı için gizli yardımcı pencere
static HWND g_desktopParent = nullptr; // Bağlanılan masaüstü katmanı (Progman veya WorkerW)

static int g_w = 0, g_h = 0, g_screenX = 0, g_screenY = 0;
static std::wstring g_dir;
static NOTIFYICONDATAW g_nid = {};

static IDCompositionDevice* g_dcomp = nullptr;
static IDCompositionTarget* g_target = nullptr;
static IDCompositionVisual* g_visual = nullptr;
static ICoreWebView2CompositionController* g_comp = nullptr;
static ICoreWebView2Controller* g_ctrl = nullptr;

static HWND g_dlg = nullptr;
static HWND g_edit = nullptr;
static HFONT g_font = nullptr;

// WebView2 "işlem bitti" bildirimleri için küçük COM sınıfı
template <class I, class T>
struct Done : I {
  using Fn = void (*)(HRESULT, T*);
  LONG refs = 1;
  Fn fn;
  explicit Done(Fn f) : fn(f) {}
  virtual ~Done() {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(I)) {
      *out = static_cast<I*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) delete this;
    return n;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, T* obj) override {
    fn(hr, obj);
    return S_OK;
  }
};

static void Fail(const wchar_t* step, HRESULT hr) {
  wchar_t msg[256];
  wsprintfW(msg, L"%s (0x%08X)", step, (unsigned)hr);
  MessageBoxW(nullptr, msg, L"Share Sky", MB_ICONERROR);
  PostQuitMessage(1);
}

static void CalcPlacement() {
  int dpi = (int)GetDpiForSystem();
  g_w = MulDiv(320, dpi, 96);
  g_h = MulDiv(260, dpi, 96);
  int pad = MulDiv(24, dpi, 96);
  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  g_screenX = work.right - g_w - pad;
  g_screenY = work.top + pad;
}

// Widget'ı hem Windows 11 24H2+ hem Windows 10/11 (23H2-) üzerinde masaüstü dosyalarının arkasına bağlar
static bool AttachToDesktop() {
  if (!g_hwnd) return false;
  HWND progman = FindWindowW(L"Progman", nullptr);
  if (!progman) return false;

  DWORD_PTR res = 0;
  SendMessageTimeoutW(progman, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);
  SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);

  HWND parent = nullptr;
  HWND insertAfter = HWND_TOP;
  HWND defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
  HWND childWorker = FindWindowExW(progman, nullptr, L"WorkerW", nullptr);

  if (defView && childWorker) {
    // Windows 11 24H2+: Progman içinde SHELLDLL_DefView'in (dosyaların) hemen arkasına,
    // duvar kağıdını çizen alt WorkerW'nin ise önüne yerleştir.
    parent = progman;
    insertAfter = defView;
  } else {
    // Windows 10 / Windows 11 (23H2 ve öncesi): SHELLDLL_DefView taşıyan pencerenin
    // arkasındaki üst seviye WorkerW katmanını bul.
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
      if (FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr)) {
        *reinterpret_cast<HWND*>(lp) = FindWindowExW(nullptr, hwnd, L"WorkerW", nullptr);
        return FALSE;
      }
      return TRUE;
    }, reinterpret_cast<LPARAM>(&parent));
    insertAfter = HWND_TOP;
  }

  if (!parent) return false;

  // WS_CHILD dönüşümünün manifest gerektirmeden çalışması için WS_EX_LAYERED kaldırılır
  LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
  SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE,
      (ex & ~(WS_EX_LAYERED | WS_EX_TRANSPARENT)) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);

  LONG_PTR st = GetWindowLongPtrW(g_hwnd, GWL_STYLE);
  SetWindowLongPtrW(g_hwnd, GWL_STYLE,
      (st & ~WS_POPUP) | WS_CHILD | WS_DISABLED | WS_CLIPSIBLINGS);

  SetParent(g_hwnd, parent);

  POINT pt = {g_screenX, g_screenY};
  ScreenToClient(parent, &pt);
  SetWindowPos(g_hwnd, insertAfter, pt.x, pt.y, g_w, g_h,
               SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);

  g_desktopParent = parent;
  return true;
}

// Duvar kağıdı değişimi veya Explorer yenilenmesinde simgelerin arkasındaki sırayı korur
static void EnsureDesktopOrder() {
  if (!g_hwnd) return;
  if (!g_desktopParent || !IsWindow(g_desktopParent) || GetParent(g_hwnd) != g_desktopParent) {
    AttachToDesktop();
    return;
  }
  HWND progman = FindWindowW(L"Progman", nullptr);
  if (g_desktopParent == progman) {
    HWND dv = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (dv && GetWindow(dv, GW_HWNDNEXT) != g_hwnd) {
      SetWindowPos(g_hwnd, dv, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
  }
}

static void RepositionWidget() {
  CalcPlacement();
  if (!g_hwnd) return;
  if (g_desktopParent && IsWindow(g_desktopParent) && GetParent(g_hwnd) == g_desktopParent) {
    POINT pt = {g_screenX, g_screenY};
    ScreenToClient(g_desktopParent, &pt);
    HWND progman = FindWindowW(L"Progman", nullptr);
    HWND after = (g_desktopParent == progman)
        ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr)
        : HWND_TOP;
    SetWindowPos(g_hwnd, after ? after : HWND_TOP, pt.x, pt.y, g_w, g_h, SWP_NOACTIVATE);
  } else {
    SetWindowPos(g_hwnd, HWND_BOTTOM, g_screenX, g_screenY, g_w, g_h, SWP_NOACTIVATE);
  }
  if (g_ctrl) {
    RECT rc = {0, 0, g_w, g_h};
    g_ctrl->put_Bounds(rc);
  }
}

static void OnController(HRESULT hr, ICoreWebView2CompositionController* comp) {
  if (FAILED(hr) || !comp) return Fail(L"WebView2 controller", hr);
  g_comp = comp;
  g_comp->AddRef();
  hr = g_comp->QueryInterface(IID_PPV_ARGS(&g_ctrl));
  if (FAILED(hr)) return Fail(L"ICoreWebView2Controller", hr);

  ICoreWebView2Controller2* c2 = nullptr;
  if (SUCCEEDED(g_ctrl->QueryInterface(IID_PPV_ARGS(&c2)))) {
    COREWEBVIEW2_COLOR clear = {0, 0, 0, 0};
    c2->put_DefaultBackgroundColor(clear);
    c2->Release();
  }
  RECT rc = {0, 0, g_w, g_h};
  g_ctrl->put_Bounds(rc);
  g_comp->put_RootVisualTarget(g_visual);
  g_dcomp->Commit();

  if (!AttachToDesktop()) {
    // Yedek: masaüstü katmanı bulunamazsa tıklama geçirgen olarak en alta koy
    LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED | WS_EX_TRANSPARENT);
    SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);
    SetWindowPos(g_hwnd, HWND_BOTTOM, g_screenX, g_screenY, g_w, g_h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }

  g_ctrl->put_IsVisible(TRUE);
  g_ctrl->NotifyParentWindowPositionChanged();
  SetTimer(g_trayHwnd, 1, 2500, nullptr);

  ICoreWebView2* web = nullptr;
  ICoreWebView2_3* web3 = nullptr;
  hr = g_ctrl->get_CoreWebView2(&web);
  if (SUCCEEDED(hr)) hr = web->QueryInterface(IID_PPV_ARGS(&web3));
  if (FAILED(hr)) return Fail(L"ICoreWebView2_3", hr);
  web3->SetVirtualHostNameToFolderMapping(L"sky.example", g_dir.c_str(),
      COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
  web3->Navigate(L"https://sky.example/sky.html");
  web3->Release();
  web->Release();
}

static void OnEnvironment(HRESULT hr, ICoreWebView2Environment* env) {
  if (FAILED(hr) || !env) return Fail(L"WebView2 ortam\u0131", hr);
  ICoreWebView2Environment3* env3 = nullptr;
  hr = env->QueryInterface(IID_PPV_ARGS(&env3));
  if (FAILED(hr)) return Fail(L"WebView2 Runtime eski", hr);
  auto* h = new Done<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler,
                     ICoreWebView2CompositionController>(OnController);
  hr = env3->CreateCoreWebView2CompositionController(g_hwnd, h);
  h->Release();
  env3->Release();
  if (FAILED(hr)) Fail(L"CompositionController", hr);
}

static void SendCityToWeb(const wchar_t* city) {
  if (!g_ctrl || !city || !*city) return;
  ICoreWebView2* web = nullptr;
  if (SUCCEEDED(g_ctrl->get_CoreWebView2(&web)) && web) {
    web->PostWebMessageAsString(city);
    web->Release();
  }
}

static LRESULT CALLBACK CityDlgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case DM_GETDEFID:
      return MAKELONG(IDOK, DC_HASDEFID);
    case WM_COMMAND:
      if (LOWORD(wp) == IDOK) {
        wchar_t buf[128] = {};
        GetWindowTextW(g_edit, buf, 128);
        if (buf[0]) SendCityToWeb(buf);
        DestroyWindow(h);
        return 0;
      }
      if (LOWORD(wp) == IDCANCEL) {
        DestroyWindow(h);
        return 0;
      }
      break;
    case WM_CLOSE:
      DestroyWindow(h);
      return 0;
    case WM_DESTROY:
      g_dlg = nullptr;
      g_edit = nullptr;
      return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

static void ShowCityDialog() {
  if (g_dlg) {
    SetForegroundWindow(g_dlg);
    SetFocus(g_edit);
    return;
  }
  HINSTANCE inst = GetModuleHandleW(nullptr);
  static bool reg = false;
  if (!reg) {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = CityDlgProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"ShareSkyCityDlg";
    RegisterClassW(&wc);
    reg = true;
  }

  int dpi = (int)GetDpiForSystem();
  auto S = [dpi](int v) { return MulDiv(v, dpi, 96); };
  if (!g_font) {
    g_font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
  }

  DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
  DWORD exStyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
  RECT wr = {0, 0, S(310), S(114)};
  AdjustWindowRectExForDpi(&wr, style, FALSE, exStyle, dpi);
  int ww = wr.right - wr.left, wh = wr.bottom - wr.top;

  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  int wx = work.left + (work.right - work.left - ww) / 2;
  int wy = work.top + (work.bottom - work.top - wh) / 2;

  g_dlg = CreateWindowExW(exStyle, L"ShareSkyCityDlg", L"\u015Eehir Ayarla", style,
      wx, wy, ww, wh, nullptr, nullptr, inst, nullptr);
  if (!g_dlg) return;

  RECT rc;
  GetClientRect(g_dlg, &rc);
  int cw = rc.right, pad = S(14);

  HWND lbl = CreateWindowExW(0, L"STATIC",
      L"\u015Eehir ad\u0131 veya enlem, boylam (\u00F6rn: \u0130stanbul):",
      WS_CHILD | WS_VISIBLE, pad, S(12), cw - pad * 2, S(20), g_dlg, nullptr, inst, nullptr);
  g_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
      pad, S(36), cw - pad * 2, S(26), g_dlg, (HMENU)100, inst, nullptr);
  HWND ok = CreateWindowExW(0, L"BUTTON", L"Tamam",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
      cw - pad - S(168), S(74), S(80), S(28), g_dlg, (HMENU)IDOK, inst, nullptr);
  HWND cancel = CreateWindowExW(0, L"BUTTON", L"\u0130ptal",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP,
      cw - pad - S(80), S(74), S(80), S(28), g_dlg, (HMENU)IDCANCEL, inst, nullptr);

  HWND ctrls[] = {lbl, g_edit, ok, cancel};
  for (HWND c : ctrls) SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);

  ShowWindow(g_dlg, SW_SHOW);
  SetForegroundWindow(g_dlg);
  SetFocus(g_edit);
}

static LRESULT CALLBACK SkyWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_NCHITTEST:
      return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATEANDEAT;
    case WM_ERASEBKGND:
      return 1;
  }
  return DefWindowProcW(h, m, wp, lp);
}

static LRESULT CALLBACK TrayWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (g_msgTaskbarCreated && m == g_msgTaskbarCreated) {
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    g_desktopParent = nullptr;
    AttachToDesktop();
    return 0;
  }
  switch (m) {
    case WM_TIMER:
      if (wp == 1) EnsureDesktopOrder();
      return 0;
    case WM_DISPLAYCHANGE:
      RepositionWidget();
      return 0;
    case WM_SETTINGCHANGE:
      if (wp == SPI_SETWORKAREA) RepositionWidget();
      return 0;
    case WM_TRAY:
      if (LOWORD(lp) == WM_LBUTTONDBLCLK) {
        ShowCityDialog();
      } else if (LOWORD(lp) == WM_RBUTTONUP) {
        POINT pt;
        GetCursorPos(&pt);
        HMENU cities = CreatePopupMenu();
        AppendMenuW(cities, MF_STRING, 10, L"\u0130stanbul");
        AppendMenuW(cities, MF_STRING, 11, L"Ankara");
        AppendMenuW(cities, MF_STRING, 12, L"\u0130zmir");
        AppendMenuW(cities, MF_STRING, 13, L"Bursa");
        AppendMenuW(cities, MF_STRING, 14, L"Antalya");
        AppendMenuW(cities, MF_STRING, 15, L"Viyana");

        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, 2, L"\u015Eehir Ara / Ayarla...");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)cities, L"H\u0131zl\u0131 \u015Eehir");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, 1, L"\u00C7\u0131k\u0131\u015F");

        // g_hwnd yerine gizli g_trayHwnd öne alınır; masaüstü Z-sırası bozulmaz
        SetForegroundWindow(h);
        int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, h, nullptr);
        DestroyMenu(menu);
        if (cmd == 1) {
          DestroyWindow(h);
        } else if (cmd == 2) {
          ShowCityDialog();
        } else if (cmd >= 10 && cmd <= 15) {
          const wchar_t* presets[] = {
            L"\u0130stanbul", L"Ankara", L"\u0130zmir", L"Bursa", L"Antalya", L"Viyana"
          };
          SendCityToWeb(presets[cmd - 10]);
        }
      }
      return 0;
    case WM_DESTROY:
      KillTimer(h, 1);
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      if (g_dlg) DestroyWindow(g_dlg);
      if (g_ctrl) g_ctrl->Close();
      if (g_hwnd) DestroyWindow(g_hwnd);
      if (g_font) {
        DeleteObject(g_font);
        g_font = nullptr;
      }
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(hr)) return 1;

  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  g_dir = path;
  g_dir.erase(g_dir.find_last_of(L'\\'));
  if (GetFileAttributesW((g_dir + L"\\sky.html").c_str()) == INVALID_FILE_ATTRIBUTES) {
    MessageBoxW(nullptr, L"sky.html, exe ile ayn\u0131 klas\u00F6rde olmal\u0131.", L"Share Sky", MB_ICONERROR);
    return 1;
  }

  g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

  WNDCLASSW wcSky = {};
  wcSky.lpfnWndProc = SkyWndProc;
  wcSky.hInstance = inst;
  wcSky.lpszClassName = L"ShareSkySurface";
  RegisterClassW(&wcSky);

  WNDCLASSW wcTray = {};
  wcTray.lpfnWndProc = TrayWndProc;
  wcTray.hInstance = inst;
  wcTray.lpszClassName = L"ShareSkyTray";
  RegisterClassW(&wcTray);

  g_trayHwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
      wcTray.lpszClassName, L"Share Sky Tray", WS_POPUP,
      0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
  if (!g_trayHwnd) return 1;

  CalcPlacement();

  g_hwnd = CreateWindowExW(
      WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
      wcSky.lpszClassName, L"Share Sky", WS_POPUP,
      g_screenX, g_screenY, g_w, g_h,
      nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;

  hr = DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&g_dcomp));
  if (SUCCEEDED(hr)) hr = g_dcomp->CreateTargetForHwnd(g_hwnd, TRUE, &g_target);
  if (SUCCEEDED(hr)) hr = g_dcomp->CreateVisual(&g_visual);
  if (SUCCEEDED(hr)) hr = g_target->SetRoot(g_visual);
  if (FAILED(hr)) {
    Fail(L"DirectComposition", hr);
    return 1;
  }

  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_trayHwnd;
  g_nid.uID = 1;
  g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  g_nid.uCallbackMessage = WM_TRAY;
  g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  lstrcpyW(g_nid.szTip, L"Share Sky");
  Shell_NotifyIconW(NIM_ADD, &g_nid);

  wchar_t local[MAX_PATH] = L"";
  GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  std::wstring data = std::wstring(local) + L"\\ShareSky";

  auto* h = new Done<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
                     ICoreWebView2Environment>(OnEnvironment);
  hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, data.c_str(), nullptr, h);
  h->Release();
  if (FAILED(hr)) Fail(L"WebView2 Runtime bulunamad\u0131", hr);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (g_dlg && IsDialogMessageW(g_dlg, &msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CoUninitialize();
  return (int)msg.wParam;
}
