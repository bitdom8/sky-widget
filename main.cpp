// main.cpp — Windows: şeffaf, tıklama geçirgen masaüstü gökyüzü widget'ı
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
static HWND g_hwnd = nullptr;
static int g_w = 0, g_h = 0;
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

// Masaüstü simgelerinin (SHELLDLL_DefView) arkasındaki WorkerW katmanını bulur
static HWND FindDesktopWorkerW() {
  HWND progman = FindWindowW(L"Progman", nullptr);
  if (progman) {
    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);
  }
  HWND workerw = nullptr;
  EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
    HWND defView = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView) {
      *reinterpret_cast<HWND*>(lParam) = FindWindowExW(nullptr, hwnd, L"WorkerW", nullptr);
    }
    return TRUE;
  }, reinterpret_cast<LPARAM>(&workerw));
  return workerw;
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

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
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
      Shell_NotifyIconW(NIM_DELETE, &g_nid);
      if (g_dlg) DestroyWindow(g_dlg);
      if (g_font) {
        DeleteObject(g_font);
        g_font = nullptr;
      }
      if (g_ctrl) g_ctrl->Close();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(hr)) return 1;

  // exe'nin bulunduğu klasör
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  g_dir = path;
  g_dir.erase(g_dir.find_last_of(L'\\'));
  if (GetFileAttributesW((g_dir + L"\\sky.html").c_str()) == INVALID_FILE_ATTRIBUTES) {
    MessageBoxW(nullptr, L"sky.html, exe ile ayn\u0131 klas\u00F6rde olmal\u0131.", L"Share Sky", MB_ICONERROR);
    return 1;
  }

  WNDCLASSW wc = {};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.lpszClassName = L"ShareSky";
  RegisterClassW(&wc);

  // Sağ üst köşe (ekran ölçeğine göre)
  int dpi = (int)GetDpiForSystem();
  g_w = MulDiv(320, dpi, 96);
  g_h = MulDiv(260, dpi, 96);
  int pad = MulDiv(24, dpi, 96);
  RECT work;
  SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

  g_hwnd = CreateWindowExW(
      WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
      wc.lpszClassName, L"Share Sky", WS_POPUP,
      work.right - g_w - pad, work.top + pad, g_w, g_h,
      nullptr, nullptr, inst, nullptr);
  if (!g_hwnd) return 1;
  SetLayeredWindowAttributes(g_hwnd, 0, 255, LWA_ALPHA);

  HWND workerW = FindDesktopWorkerW();
  if (workerW) {
    SetParent(g_hwnd, workerW);
    SetWindowLongPtrW(g_hwnd, GWL_STYLE, (GetWindowLongPtrW(g_hwnd, GWL_STYLE) & ~WS_POPUP) | WS_CHILD);
    SetWindowPos(g_hwnd, HWND_TOP, work.right - g_w - pad, work.top + pad, g_w, g_h, SWP_FRAMECHANGED | SWP_NOACTIVATE);
  }

  hr = DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&g_dcomp));
  if (SUCCEEDED(hr)) hr = g_dcomp->CreateTargetForHwnd(g_hwnd, TRUE, &g_target);
  if (SUCCEEDED(hr)) hr = g_dcomp->CreateVisual(&g_visual);
  if (SUCCEEDED(hr)) hr = g_target->SetRoot(g_visual);
  if (FAILED(hr)) {
    Fail(L"DirectComposition", hr);
    return 1;
  }
  ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);

  g_nid.cbSize = sizeof(g_nid);
  g_nid.hWnd = g_hwnd;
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
