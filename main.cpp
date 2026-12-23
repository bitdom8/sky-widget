// main.cpp — Şeffaf, tıklama geçirgen Windows masaüstü gökyüzü widget'ı
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <wrl.h>
#include <string>
#include "WebView2.h"

using namespace Microsoft::WRL;

static ComPtr<ICoreWebView2Controller> g_ctrl;
static ComPtr<ICoreWebView2> g_wv;

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_SIZE && g_ctrl) {
    RECT rc; GetClientRect(hwnd, &rc);
    g_ctrl->put_Bounds(rc);
  } else if (msg == WM_DESTROY) {
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProc(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  const wchar_t* cls = L"ShareSkyWidget";
  WNDCLASS wc = {};
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInst;
  wc.lpszClassName = cls;
  RegisterClass(&wc);

  const int W = 320, H = 260;
  int sw = GetSystemMetrics(SM_CXSCREEN);
  int x = sw - W - 24, y = 24; // Sağ üst köşe

  HWND hwnd = CreateWindowEx(
    WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
    cls, L"Share Sky", WS_POPUP, x, y, W, H,
    nullptr, nullptr, hInst, nullptr);

  SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);

  // Çalıştırıldığı klasördeki sky.html yolunu al
  wchar_t dir[MAX_PATH];
  GetModuleFileName(nullptr, dir, MAX_PATH);
  std::wstring path(dir);
  path = path.substr(0, path.find_last_of(L"\\/"));
  std::wstring url = L"file:///" + path + L"/sky.html";
  for (auto& ch : url) if (ch == L'\\') ch = L'/';

  CreateCoreWebView2EnvironmentWithOptions(nullptr, nullptr, nullptr,
    Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
      [hwnd, url](HRESULT, ICoreWebView2Environment* env) -> HRESULT {
        env->CreateCoreWebView2Controller(hwnd,
          Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [hwnd, url](HRESULT, ICoreWebView2Controller* ctrl) -> HRESULT {
              if (!ctrl) return S_OK;
              g_ctrl = ctrl;
              g_ctrl->get_CoreWebView2(&g_wv);

              // Arka planı tamamen şeffaf yap
              ComPtr<ICoreWebView2Controller2> c2;
              if (SUCCEEDED(ctrl->QueryInterface(IID_PPV_ARGS(&c2)))) {
                COREWEBVIEW2_COLOR trans = { 0, 0, 0, 0 };
                c2->put_DefaultBackgroundColor(trans);
              }

              RECT rc; GetClientRect(hwnd, &rc);
              g_ctrl->put_Bounds(rc);
              g_wv->Navigate(url.c_str());
              return S_OK;
            }).Get());
        return S_OK;
      }).Get());

  MSG msg;
  while (GetMessage(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }
  CoUninitialize();
  return 0;
}
