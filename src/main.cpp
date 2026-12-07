// ============================================================================
//  UltraAmbient — ambient light that fills the black side bars of ultrawide screens
//  Win32 + Direct3D 11 + DXGI Desktop Duplication. No external dependencies.
// ============================================================================
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "resource.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

static const UINT WM_TRAY = WM_APP + 1;
static const int HOTKEY_TOGGLE = 1;

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
struct Settings {
    int enabled = 1;
    int mode = 0;            // 0=auto, 1=16:9, 2=16:10, 3=4:3, 4=21:9
    int alwaysOn = 0;        // active even when nothing is fullscreen
    int intensity = 100;     // %
    int saturation = 115;    // %
    int depth = 22;          // % of the game width stretched into each bar
    int fade = 30;           // % darkening towards the outer edge
    int smoothingMs = 40;    // temporal smoothing time constant
    int maxFps = 60;
    int monitor = 0;         // 0=auto (widest), otherwise index 1..N
    int blackThreshold = 12; // "black" threshold for detection (0..255)
    int excludeFromCapture = 1;
    int debugLog = 0;
    int language = 0;        // 0=auto (Windows UI language), 1=English, 2=French
};
static Settings S;
static std::wstring g_dir, g_ini;

struct KeyDef { const wchar_t* name; int Settings::*field; int lo, hi; };
static const KeyDef kKeys[] = {
    {L"Enabled", &Settings::enabled, 0, 1},
    {L"Mode", &Settings::mode, 0, 4},
    {L"AlwaysOn", &Settings::alwaysOn, 0, 1},
    {L"Intensity", &Settings::intensity, 0, 400},
    {L"Saturation", &Settings::saturation, 0, 300},
    {L"Depth", &Settings::depth, 1, 100},
    {L"Fade", &Settings::fade, 0, 100},
    {L"SmoothingMs", &Settings::smoothingMs, 0, 2000},
    {L"MaxFps", &Settings::maxFps, 10, 500},
    {L"Monitor", &Settings::monitor, 0, 16},
    {L"BlackThreshold", &Settings::blackThreshold, 0, 80},
    {L"ExcludeFromCapture", &Settings::excludeFromCapture, 0, 1},
    {L"DebugLog", &Settings::debugLog, 0, 1},
    {L"Language", &Settings::language, 0, 2},
};

// ---------------------------------------------------------------------------
// Localization (English / French)
// ---------------------------------------------------------------------------
static bool g_french = false;
static void ApplyLanguage() {
    if (S.language == 1) g_french = false;
    else if (S.language == 2) g_french = true;
    else g_french = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH;
}
static const wchar_t* T(const wchar_t* en, const wchar_t* fr) { return g_french ? fr : en; }

static void InitPaths() {
    wchar_t* appdata = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) {
        g_dir = std::wstring(appdata) + L"\\UltraAmbient";
        CoTaskMemFree(appdata);
    } else {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        g_dir = p; g_dir = g_dir.substr(0, g_dir.find_last_of(L'\\'));
    }
    CreateDirectoryW(g_dir.c_str(), nullptr);
    g_ini = g_dir + L"\\settings.ini";
}

static void SaveSettings() {
    for (auto& k : kKeys)
        WritePrivateProfileStringW(L"UltraAmbient", k.name, std::to_wstring(S.*k.field).c_str(), g_ini.c_str());
}

// Returns true if the file already existed.
static bool LoadSettings() {
    bool existed = GetFileAttributesW(g_ini.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!existed) {
        const char* hdr =
            "; UltraAmbient settings - edit here, then tray menu > Reload settings\r\n"
            "; Mode           : 0=Auto (detection) 1=16:9 2=16:10 3=4:3 4=21:9\r\n"
            "; Intensity      : glow brightness in % (100 = neutral)\r\n"
            "; Saturation     : color saturation in % (100 = neutral)\r\n"
            "; Depth          : share of the game image (% of its width) stretched into each bar\r\n"
            "; Fade           : darkening towards the outer screen edges (0-100)\r\n"
            "; SmoothingMs    : temporal smoothing in ms (small = very responsive)\r\n"
            "; MaxFps         : max bar update rate\r\n"
            "; Monitor        : 0=auto (widest display), 1..N = specific display\r\n"
            "; AlwaysOn       : 1 = active even when no fullscreen app has focus\r\n"
            "; BlackThreshold : level (0-255) below which a pixel counts as black for detection\r\n"
            "; ExcludeFromCapture : 1 = bars are invisible to screenshots/streams (needed for auto-detection)\r\n"
            "; Language       : 0=auto (Windows language) 1=English 2=French\r\n"
            "; DebugLog       : 1 = write log.txt next to this file\r\n\r\n";
        HANDLE f = CreateFileW(g_ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(f, hdr, (DWORD)strlen(hdr), &w, nullptr); CloseHandle(f); }
    }
    Settings d;
    for (auto& k : kKeys) {
        int v = (int)GetPrivateProfileIntW(L"UltraAmbient", k.name, d.*k.field, g_ini.c_str());
        S.*k.field = std::clamp(v, k.lo, k.hi);
    }
    if (!existed) SaveSettings();
    return existed;
}

static void Log(const char* fmt, ...) {
    if (!S.debugLog) return;
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    FILE* f = _wfopen((g_dir + L"\\log.txt").c_str(), L"a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "%02d:%02d:%02d.%03d %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
    fclose(f);
}

static double Now() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}

static void WaitMsg(DWORD ms) { MsgWaitForMultipleObjects(0, nullptr, FALSE, ms, QS_ALLINPUT); }

// ---------------------------------------------------------------------------
// Startup (HKCU Run)
// ---------------------------------------------------------------------------
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool IsStartupEnabled() {
    wchar_t buf[MAX_PATH * 2]; DWORD sz = sizeof buf;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"UltraAmbient", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS;
}
static void SetStartup(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
        std::wstring v = L"\"" + std::wstring(p) + L"\"";
        RegSetValueExW(k, L"UltraAmbient", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"UltraAmbient");
    }
    RegCloseKey(k);
}

// ---------------------------------------------------------------------------
// Shaders (compiled once at runtime with d3dcompiler_47, part of Windows 10+)
// ---------------------------------------------------------------------------
static const char kShaderSrc[] = R"HLSL(
cbuffer CB : register(b0) { float4 p0; float4 p1; float4 p2; float4 p3; };
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
Texture2D t2 : register(t2);   // what the app itself draws under the bar (player controls...)
SamplerState sLin : register(s0);

struct VSO { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

VSO VSMain(uint id : SV_VertexID) {
    VSO o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float3 ToLinear(float3 c) {
    return (c <= 0.04045) ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4);
}
float3 ToSrgb(float3 c) {
    c = saturate(c);
    return (c <= 0.0031308) ? c * 12.92 : 1.055 * pow(abs(c), 1.0 / 2.4) - 0.055;
}

// Separable gaussian. p0 = (stepU, stepV, sigma in taps, linearize)
float4 PSBlur(VSO i) : SV_Target {
    float3 acc = 0; float ws = 0;
    float inv = 1.0 / (2.0 * p0.z * p0.z);
    [unroll] for (int k = -12; k <= 12; k++) {
        float w = exp(-(float)(k * k) * inv);
        float3 c = t0.SampleLevel(sLin, i.uv + p0.xy * k, 0).rgb;
        if (p0.w > 0.5) c = ToLinear(c);
        acc += c * w; ws += w;
    }
    return float4(acc / ws, 1);
}

// Temporal smoothing. p0.x = alpha
float4 PSBlend(VSO i) : SV_Target {
    float3 a = t0.SampleLevel(sLin, i.uv, 0).rgb;
    float3 b = t1.SampleLevel(sLin, i.uv, 0).rgb;
    return float4(lerp(a, b, p0.x), 1);
}

// Smooth cubic B-spline upsampling with 4 bilinear taps.
float3 Bicubic(Texture2D tex, float2 uv, float2 size) {
    float2 st = uv * size - 0.5;
    float2 i = floor(st);
    float2 f = st - i;
    float2 f2 = f * f, f3 = f2 * f;
    float2 w0 = (-f3 + 3.0 * f2 - 3.0 * f + 1.0) / 6.0;
    float2 w1 = (3.0 * f3 - 6.0 * f2 + 4.0) / 6.0;
    float2 w2 = (-3.0 * f3 + 3.0 * f2 + 3.0 * f + 1.0) / 6.0;
    float2 w3 = f3 / 6.0;
    float2 g0 = w0 + w1, g1 = w2 + w3;
    float2 h0 = (i - 1.0 + w1 / g0 + 0.5) / size;
    float2 h1 = (i + 1.0 + w3 / g1 + 0.5) / size;
    float3 a = tex.SampleLevel(sLin, float2(h0.x, h0.y), 0).rgb;
    float3 b = tex.SampleLevel(sLin, float2(h1.x, h0.y), 0).rgb;
    float3 c = tex.SampleLevel(sLin, float2(h0.x, h1.y), 0).rgb;
    float3 d = tex.SampleLevel(sLin, float2(h1.x, h1.y), 0).rgb;
    return g0.y * (g0.x * a + g1.x * b) + g1.y * (g0.x * c + g1.x * d);
}

float Hash(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

// Bars. p0 = (originX, originY, cx0, cx1)  p1 = (cy0, cy1, monW, uiBlackLevel)
//       p2 = (depth, fade, intensity, saturation)  p3 = (nearW, nearH, farW, farH)
float4 PSBar(VSO i) : SV_Target {
    float2 px = i.pos.xy + p0.xy;
    bool left = px.x < p0.z;
    float barW = left ? p0.z : (p1.z - p0.w);
    float d = left ? (p0.z - px.x) : (px.x - p0.w);
    float dn = saturate(d / max(barW, 1.0));
    float u = dn * p2.x;
    u = left ? u : 1.0 - u;
    float v = saturate((px.y - p1.x) / max(p1.y - p1.x, 1.0));
    float2 uv = float2(u, v);
    float3 cn = Bicubic(t0, uv, p3.xy);
    float3 cf = Bicubic(t1, uv, p3.zw);
    float3 c = lerp(cn, cf, smoothstep(0.0, 0.65, dn));
    c *= 1.0 - p2.y * pow(dn, 1.5);
    float l = dot(c, float3(0.2126, 0.7152, 0.0722));
    c = max(lerp(l.xxx, c, p2.w), 0.0);
    c *= p2.z;
    float3 s = ToSrgb(c);
    s += (Hash(px) + Hash(px + 17.13) - 1.0) / 255.0;   // dithering against banding

    // Overlay whatever the app draws in the bar area (video player controls, HUD...) on top
    // of the glow. That area is black, so the app pixels are their own coverage over black:
    // result = ui + glow * (1 - coverage). Pure black lets the glow through untouched.
    float3 ui = t2.Load(int3(int2(i.pos.xy), 0)).rgb;
    ui = saturate((ui - p1.w) / (1.0 - p1.w));
    float a = max(ui.r, max(ui.g, ui.b));
    s = ui + saturate(s) * (1.0 - a);
    return float4(s, 1);
}
)HLSL";

static ComPtr<ID3DBlob> g_bVS, g_bBlur, g_bBlend, g_bBar;

static bool CompileOne(const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
    if (out) return true;
    ComPtr<ID3DBlob> err;
    HRESULT hr = D3DCompile(kShaderSrc, sizeof(kShaderSrc) - 1, "UltraAmbient", nullptr, nullptr, entry, target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &err);
    if (FAILED(hr)) {
        Log("Shader %s failed: %s", entry, err ? (const char*)err->GetBufferPointer() : "?");
        out.Reset();
        return false;
    }
    return true;
}
static bool CompileShaders() {
    return CompileOne("VSMain", "vs_4_0", g_bVS) && CompileOne("PSBlur", "ps_4_0", g_bBlur) &&
           CompileOne("PSBlend", "ps_4_0", g_bBlend) && CompileOne("PSBar", "ps_4_0", g_bBar);
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
struct RT {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
    UINT w = 0, h = 0;
    void Reset() { tex.Reset(); rtv.Reset(); srv.Reset(); w = h = 0; }
};

struct Bar {
    HWND hwnd = nullptr;
    ComPtr<IDXGISwapChain1> sc;
    ComPtr<ID3D11RenderTargetView> rtv;
    RECT rc{};
    int w = 0, h = 0;
    bool visible = false;
    // Copy of what the app draws under this bar (needs WDA_EXCLUDEFROMCAPTURE)
    ComPtr<ID3D11Texture2D> ui;
    ComPtr<ID3D11ShaderResourceView> uiSrv;
    int uiW = 0, uiH = 0;
    bool uiValid = false;
};

struct OutputInfo {
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC desc{};
};

static std::vector<OutputInfo> EnumOutputs(IDXGIFactory1* f) {
    std::vector<OutputInfo> v;
    for (UINT ai = 0;; ai++) {
        ComPtr<IDXGIAdapter1> a;
        if (f->EnumAdapters1(ai, &a) == DXGI_ERROR_NOT_FOUND) break;
        for (UINT oi = 0;; oi++) {
            ComPtr<IDXGIOutput> o;
            if (a->EnumOutputs(oi, &o) == DXGI_ERROR_NOT_FOUND) break;
            OutputInfo info; info.adapter = a; info.output = o;
            o->GetDesc(&info.desc);
            if (info.desc.AttachedToDesktop) v.push_back(info);
        }
    }
    return v;
}

enum FgKind { FG_NONE = 0, FG_FULL, FG_PARTIAL, FG_OTHER };

static bool IsShellWindow(HWND h) {
    wchar_t cls[96];
    if (!GetClassNameW(h, cls, 96)) return false;
    static const wchar_t* shell[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"NotifyIconOverflowWindow",
        L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow", L"TopLevelWindowForOverflowXamlIsland",
        L"ForegroundStaging", L"MultitaskingViewFrame", L"TaskListThumbnailWnd"};
    for (auto s : shell) if (!wcscmp(cls, s)) return true;
    return false;
}

// Ratios offered in the menu (index = Settings::mode)
static const double kModeRatios[] = {0.0, 16.0 / 9.0, 16.0 / 10.0, 4.0 / 3.0, 43.0 / 18.0};
// Standard ratios used by auto-detection
static const double kStdRatios[] = {5.0 / 4.0, 4.0 / 3.0, 3.0 / 2.0, 16.0 / 10.0, 16.0 / 9.0, 1.85, 2.0,
                                    64.0 / 27.0, 43.0 / 18.0, 2.4};

static const int kDetectRows = 6;

// ---------------------------------------------------------------------------
// App
// ---------------------------------------------------------------------------
struct App {
    HINSTANCE hinst = nullptr;
    HWND msgWnd = nullptr;
    HICON iconSmall = nullptr, iconBig = nullptr;
    NOTIFYICONDATAW nid{};
    UINT taskbarCreatedMsg = 0;
    Bar bars[2];
    bool barsShown = false;
    bool excludeOk = false;

    // Output
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    HMONITOR hmon = nullptr;
    RECT monRect{};
    int monW = 0, monH = 0;

    // GPU
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> psBlur, psBlend, psBar;
    ComPtr<ID3D11SamplerState> samp;
    ComPtr<ID3D11Buffer> cb;
    bool srgbMips = false;

    ComPtr<ID3D11Texture2D> contentTex;
    ComPtr<ID3D11ShaderResourceView> contentSrvAll, contentSrvL;
    int contentW = 0, contentH = 0;
    UINT mipL = 0, nearW = 0, nearH = 0, farW = 0, farH = 0;
    RT tmpA, nearNew, nearA, nearB, tmpB, farRT;
    bool nearFlip = false, resetTemporal = true, haveNear = false;

    ComPtr<ID3D11Texture2D> staging;
    bool stagingPending = false;

    // State
    FgKind fgKind = FG_NONE;
    RECT fgRect{};
    HWND tracked = nullptr, detHwnd = nullptr;
    int detW = 0;  // detected content width (== monW: no bars)
    int pendW = 0, pendCount = 0; bool pendGrow = false;
    int lastL = 0, lastR = 0; bool lastSampleValid = false; double lastSampleTime = 0;
    RECT content{};
    bool forceCopy = false, pendingProcess = false, redraw = false, layoutDirty = true, displayChanged = false;
    std::vector<BYTE> meta;
    double statT = 0; int stLoops = 0, stFrames = 0, stDirty = 0, stBarDirty = 0, stRenders = 0;
    double lastUiChange = -100;
    bool dupHasImage = false;      // a real image was received since the duplication was created
    double lastFrameTime = 0, lastPoke = 0;
    HWND pokeWnd = nullptr; bool pokeShown = false;

    // Static screen: force a DWM recomposition (1 px, nearly transparent window) to get an image.
    void Poke() {
        if (!pokeWnd) return;
        pokeShown = !pokeShown;
        if (pokeShown)
            SetWindowPos(pokeWnd, HWND_TOPMOST, monRect.left, monRect.top, 1, 1,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
        else
            ShowWindow(pokeWnd, SW_HIDE);
    }

    // ------------------------------------------------------------------
    bool PickOutput() {
        ComPtr<IDXGIFactory1> f;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return false;
        auto outs = EnumOutputs(f.Get());
        if (outs.empty()) { Log("No output found"); return false; }
        int idx = -1;
        if (S.monitor >= 1 && S.monitor <= (int)outs.size()) idx = S.monitor - 1;
        else {
            double best = 0;
            for (int i = 0; i < (int)outs.size(); i++) {
                RECT r = outs[i].desc.DesktopCoordinates;
                double ar = (double)(r.right - r.left) / std::max(1L, r.bottom - r.top);
                bool primary = r.left == 0 && r.top == 0;
                if (idx < 0 || ar > best + 0.01 || (std::fabs(ar - best) <= 0.01 && primary)) { best = ar; idx = i; }
            }
        }
        f.As(&factory);
        adapter = outs[idx].adapter;
        output = outs[idx].output;
        SetMonitor(outs[idx].desc);
        Log("Output #%d: %dx%d at (%d,%d)", idx + 1, monW, monH, monRect.left, monRect.top);
        return true;
    }

    void SetMonitor(const DXGI_OUTPUT_DESC& d) {
        RECT r = d.DesktopCoordinates;
        bool changed = !EqualRect(&r, &monRect);
        monRect = r; hmon = d.Monitor;
        monW = r.right - r.left; monH = r.bottom - r.top;
        if (changed) {
            detW = monW; detHwnd = nullptr; pendCount = 0;
            SetRectEmpty(&content);
            contentW = contentH = 0;
            staging.Reset(); stagingPending = false;
            HideBars();
        }
    }

    // ------------------------------------------------------------------
    bool InitGpu() {
        if (!adapter && !PickOutput()) return false;
        D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
        HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                       fls, ARRAYSIZE(fls), D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        if (FAILED(hr)) { Log("D3D11CreateDevice failed 0x%08X", (unsigned)hr); ResetGpu(); adapter.Reset(); return false; }
        if (!CompileShaders()) { ResetGpu(); return false; }
        dev->CreateVertexShader(g_bVS->GetBufferPointer(), g_bVS->GetBufferSize(), nullptr, &vs);
        dev->CreatePixelShader(g_bBlur->GetBufferPointer(), g_bBlur->GetBufferSize(), nullptr, &psBlur);
        dev->CreatePixelShader(g_bBlend->GetBufferPointer(), g_bBlend->GetBufferSize(), nullptr, &psBlend);
        dev->CreatePixelShader(g_bBar->GetBufferPointer(), g_bBar->GetBufferSize(), nullptr, &psBar);

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        dev->CreateSamplerState(&sd, &samp);

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 64; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&bd, nullptr, &cb);
        if (!vs || !psBlur || !psBlend || !psBar || !samp || !cb) { ResetGpu(); return false; }

        UINT sup = 0;
        dev->CheckFormatSupport(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, &sup);
        srgbMips = (sup & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN) && (sup & D3D11_FORMAT_SUPPORT_RENDER_TARGET);

        ComPtr<IDXGIDevice1> dd;
        if (SUCCEEDED(dev.As(&dd))) dd->SetMaximumFrameLatency(1);
        Log("GPU ready (srgbMips=%d)", (int)srgbMips);
        return true;
    }

    bool InitDup() {
        if (!output) return false;
        DXGI_OUTPUT_DESC d{};
        output->GetDesc(&d);
        SetMonitor(d);
        HRESULT hr = E_FAIL;
        ComPtr<IDXGIOutput5> o5;
        if (SUCCEEDED(output.As(&o5))) {
            DXGI_FORMAT fmts[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
            hr = o5->DuplicateOutput1(dev.Get(), 0, 1, fmts, &dup);
        }
        if (FAILED(hr)) {
            ComPtr<IDXGIOutput1> o1;
            if (SUCCEEDED(output.As(&o1))) hr = o1->DuplicateOutput(dev.Get(), &dup);
        }
        if (FAILED(hr)) {
            Log("DuplicateOutput failed 0x%08X", (unsigned)hr);
            dup.Reset();
            if (hr == DXGI_ERROR_UNSUPPORTED || hr == E_INVALIDARG) { ResetGpu(); adapter.Reset(); output.Reset(); }
            return false;
        }
        DXGI_OUTDUPL_DESC od; dup->GetDesc(&od);
        Log("Duplication ready %ux%u", od.ModeDesc.Width, od.ModeDesc.Height);
        forceCopy = true;
        dupHasImage = false;
        lastFrameTime = Now();
        return true;
    }

    void ResetGpu() {
        HideBars();
        for (auto& b : bars) {
            b.rtv.Reset(); b.sc.Reset(); b.w = b.h = 0;
            b.ui.Reset(); b.uiSrv.Reset(); b.uiW = b.uiH = 0; b.uiValid = false;
        }
        if (ctx) { ctx->ClearState(); ctx->Flush(); }
        dup.Reset();
        contentTex.Reset(); contentSrvAll.Reset(); contentSrvL.Reset();
        contentW = contentH = 0;
        tmpA.Reset(); nearNew.Reset(); nearA.Reset(); nearB.Reset(); tmpB.Reset(); farRT.Reset();
        staging.Reset(); stagingPending = false;
        vs.Reset(); psBlur.Reset(); psBlend.Reset(); psBar.Reset(); samp.Reset(); cb.Reset();
        ctx.Reset(); dev.Reset();
        haveNear = false; pendingProcess = false; resetTemporal = true;
        SetRectEmpty(&content);
        layoutDirty = true;
    }

    // ------------------------------------------------------------------
    bool MakeRT(RT& rt, UINT w, UINT h) {
        rt.Reset();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &rt.tex))) return false;
        if (FAILED(dev->CreateRenderTargetView(rt.tex.Get(), nullptr, &rt.rtv))) return false;
        if (FAILED(dev->CreateShaderResourceView(rt.tex.Get(), nullptr, &rt.srv))) return false;
        rt.w = w; rt.h = h;
        return true;
    }

    bool AllocContent(int cw, int ch) {
        contentTex.Reset(); contentSrvAll.Reset(); contentSrvL.Reset();
        mipL = 0;
        while ((ch >> mipL) > 100 && mipL < 10) mipL++;
        nearW = std::max(1, cw >> mipL); nearH = std::max(1, ch >> mipL);
        farW = std::max(1u, (nearW + 3) / 4); farH = std::max(1u, (nearH + 3) / 4);

        D3D11_TEXTURE2D_DESC td{};
        td.Width = cw; td.Height = ch; td.MipLevels = mipL + 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS; td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &contentTex))) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = srgbMips ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sd.Texture2D.MostDetailedMip = 0; sd.Texture2D.MipLevels = (UINT)-1;
        if (FAILED(dev->CreateShaderResourceView(contentTex.Get(), &sd, &contentSrvAll))) return false;
        sd.Texture2D.MostDetailedMip = mipL; sd.Texture2D.MipLevels = 1;
        if (FAILED(dev->CreateShaderResourceView(contentTex.Get(), &sd, &contentSrvL))) return false;

        if (!MakeRT(tmpA, nearW, nearH) || !MakeRT(nearNew, nearW, nearH) || !MakeRT(nearA, nearW, nearH) ||
            !MakeRT(nearB, nearW, nearH) || !MakeRT(tmpB, farW, nearH) || !MakeRT(farRT, farW, farH))
            return false;
        contentW = cw; contentH = ch;
        haveNear = false; resetTemporal = true;
        Log("Content %dx%d -> mip %u (%ux%u), far %ux%u", cw, ch, mipL, nearW, nearH, farW, farH);
        return true;
    }

    // ------------------------------------------------------------------
    void SetCB(const float* d) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(ctx->Map(cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { memcpy(m.pData, d, 64); ctx->Unmap(cb.Get(), 0); }
    }
    void SetCommonState() {
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(), nullptr, 0);
        ctx->PSSetSamplers(0, 1, samp.GetAddressOf());
        ctx->PSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        ctx->OMSetDepthStencilState(nullptr, 0);
        ctx->RSSetState(nullptr);
    }
    void Draw(ID3D11PixelShader* ps, ID3D11RenderTargetView* rtv, UINT w, UINT h,
              ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, const float* c,
              ID3D11ShaderResourceView* u = nullptr) {
        ID3D11ShaderResourceView* nul[3] = {nullptr, nullptr, nullptr};
        ctx->PSSetShaderResources(0, 3, nul);
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        D3D11_VIEWPORT vp{0, 0, (float)w, (float)h, 0, 1};
        ctx->RSSetViewports(1, &vp);
        SetCB(c);
        ID3D11ShaderResourceView* s[3] = {a, b, u};
        ctx->PSSetShaderResources(0, 3, s);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->Draw(3, 0);
    }

    // Which parts of the screen did this frame change: the game area, and/or the bar areas?
    // Presenting our own bars dirties exactly their rectangles; those are ignored for dBars,
    // otherwise every frame we draw would look like an app change under the bars (feedback loop).
    void FrameDirty(const DXGI_OUTDUPL_FRAME_INFO& fi, bool& dContent, bool& dBars) {
        dContent = dBars = false;
        if (fi.LastPresentTime.QuadPart == 0) return;  // cursor-only update
        if (fi.TotalMetadataBufferSize == 0) { dContent = dBars = true; return; }
        if (meta.size() < fi.TotalMetadataBufferSize) meta.resize(fi.TotalMetadataBufferSize);
        auto test = [&](const RECT& r) {
            RECT tmp;
            if (IntersectRect(&tmp, &r, &content)) dContent = true;
            for (auto& own : bars)
                if (own.visible && EqualRect(&r, &own.rc)) return;  // our own present
            for (auto& b : bars)
                if (b.visible && IntersectRect(&tmp, &r, &b.rc)) dBars = true;
        };
        UINT req = 0;
        if (FAILED(dup->GetFrameMoveRects((UINT)meta.size(), (DXGI_OUTDUPL_MOVE_RECT*)meta.data(), &req))) {
            dContent = dBars = true; return;
        }
        auto mv = (DXGI_OUTDUPL_MOVE_RECT*)meta.data();
        for (UINT i = 0; i < req / sizeof(DXGI_OUTDUPL_MOVE_RECT); i++) test(mv[i].DestinationRect);
        if (FAILED(dup->GetFrameDirtyRects((UINT)meta.size(), (RECT*)meta.data(), &req))) {
            dContent = dBars = true; return;
        }
        auto dr = (RECT*)meta.data();
        for (UINT i = 0; i < req / sizeof(RECT); i++) test(dr[i]);
    }

    // Grab what the app draws under each bar, to overlay it on the glow.
    void CopyBarsUI(ID3D11Texture2D* desk) {
        D3D11_TEXTURE2D_DESC dd; desk->GetDesc(&dd);
        for (auto& b : bars) {
            if (!b.visible || !b.ui) continue;
            if ((UINT)b.rc.right > dd.Width || (UINT)b.rc.bottom > dd.Height) continue;
            D3D11_BOX box{(UINT)b.rc.left, (UINT)b.rc.top, 0, (UINT)b.rc.right, (UINT)b.rc.bottom, 1};
            ctx->CopySubresourceRegion(b.ui.Get(), 0, 0, 0, 0, desk, 0, &box);
            b.uiValid = true;
        }
    }

    void CopyContent(ID3D11Texture2D* desk) {
        D3D11_TEXTURE2D_DESC dd; desk->GetDesc(&dd);
        if ((UINT)content.right > dd.Width || (UINT)content.bottom > dd.Height) return;
        D3D11_BOX b{(UINT)content.left, (UINT)content.top, 0, (UINT)content.right, (UINT)content.bottom, 1};
        ctx->CopySubresourceRegion(contentTex.Get(), 0, 0, 0, 0, desk, 0, &b);
    }

    void ProcessNear() {
        SetCommonState();
        ID3D11ShaderResourceView* nul[2] = {nullptr, nullptr};
        ctx->PSSetShaderResources(0, 2, nul);
        ctx->GenerateMips(contentSrvAll.Get());
        const float nearSigma = 2.5f;
        float c1[16] = {1.0f / nearW, 0, nearSigma, srgbMips ? 0.f : 1.f};
        Draw(psBlur.Get(), tmpA.rtv.Get(), nearW, nearH, contentSrvL.Get(), nullptr, c1);
        float c2[16] = {0, 1.0f / nearH, nearSigma, 0};
        Draw(psBlur.Get(), nearNew.rtv.Get(), nearW, nearH, tmpA.srv.Get(), nullptr, c2);
    }


    bool RenderBars(double dt, double tau) {
        SetCommonState();
        float a = (resetTemporal || tau <= 0.0005) ? 1.f : (float)(1.0 - std::exp(-dt / tau));
        resetTemporal = false;
        RT& prev = nearFlip ? nearB : nearA;
        RT& cur = nearFlip ? nearA : nearB;
        nearFlip = !nearFlip;
        float cb0[16] = {a};
        Draw(psBlend.Get(), cur.rtv.Get(), nearW, nearH, prev.srv.Get(), nearNew.srv.Get(), cb0);
        // Far field: downsample x4 + large blur (half-texel tap spacing)
        float c1[16] = {0.5f / farW, 0, 5.0f, 0};
        Draw(psBlur.Get(), tmpB.rtv.Get(), farW, nearH, cur.srv.Get(), nullptr, c1);
        float c2[16] = {0, 0.5f / farH, 5.0f, 0};
        Draw(psBlur.Get(), farRT.rtv.Get(), farW, farH, tmpB.srv.Get(), nullptr, c2);

        for (auto& b : bars) {
            if (!b.visible || !b.rtv) continue;
            float c[16] = {(float)b.rc.left, (float)b.rc.top, (float)content.left, (float)content.right,
                           (float)content.top, (float)content.bottom, (float)monW,
                           std::min(0.5f, S.blackThreshold / 255.f),
                           S.depth / 100.f, S.fade / 100.f, S.intensity / 100.f, S.saturation / 100.f,
                           (float)nearW, (float)nearH, (float)farW, (float)farH};
            // Unbound texture reads as black in the shader: no overlay
            ID3D11ShaderResourceView* ui = (b.uiValid && b.uiW == b.w && b.uiH == b.h) ? b.uiSrv.Get() : nullptr;
            Draw(psBar.Get(), b.rtv.Get(), b.w, b.h, cur.srv.Get(), farRT.srv.Get(), c, ui);
        }
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        for (auto& b : bars) {
            if (!b.visible || !b.sc) continue;
            HRESULT hr = b.sc->Present(0, 0);
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
                Log("Device lost on Present 0x%08X", (unsigned)hr);
                return false;
            }
        }
        return true;
    }

    // ------------------------------------------------------------------
    void ApplyLayout() {
        layoutDirty = false;
        RECT want[2] = {{0, content.top, content.left, content.bottom}, {content.right, content.top, monW, content.bottom}};
        want[0].top = want[1].top = 0; want[0].bottom = want[1].bottom = monH;
        ctx->OMSetRenderTargets(0, nullptr, nullptr);
        for (int i = 0; i < 2; i++) {
            Bar& b = bars[i];
            int w = want[i].right - want[i].left, h = want[i].bottom - want[i].top;
            if (w < 2 || h < 2) {
                if (b.visible) { ShowWindow(b.hwnd, SW_HIDE); b.visible = false; }
                continue;
            }
            if (!b.sc) {
                DXGI_SWAP_CHAIN_DESC1 d{};
                d.Width = w; d.Height = h; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
                d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; d.BufferCount = 1;
                d.Scaling = DXGI_SCALING_STRETCH; d.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
                HRESULT hr = factory->CreateSwapChainForHwnd(dev.Get(), b.hwnd, &d, nullptr, nullptr, &b.sc);
                if (FAILED(hr)) { Log("CreateSwapChain failed 0x%08X", (unsigned)hr); continue; }
                factory->MakeWindowAssociation(b.hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
            } else if (b.w != w || b.h != h) {
                b.rtv.Reset();
                if (FAILED(b.sc->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) { b.sc.Reset(); continue; }
            }
            if (!b.rtv) {
                ComPtr<ID3D11Texture2D> bb;
                b.sc->GetBuffer(0, IID_PPV_ARGS(&bb));
                if (bb) dev->CreateRenderTargetView(bb.Get(), nullptr, &b.rtv);
            }
            if (excludeOk && (!b.ui || b.uiW != w || b.uiH != h)) {
                b.ui.Reset(); b.uiSrv.Reset(); b.uiValid = false; b.uiW = b.uiH = 0;
                D3D11_TEXTURE2D_DESC td{};
                td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &b.ui)) &&
                    SUCCEEDED(dev->CreateShaderResourceView(b.ui.Get(), nullptr, &b.uiSrv))) { b.uiW = w; b.uiH = h; }
                else { b.ui.Reset(); b.uiSrv.Reset(); }
            }
            if (b.rc.left != want[i].left || b.rc.right != want[i].right) b.uiValid = false;
            b.w = w; b.h = h; b.rc = want[i];
            SetWindowPos(b.hwnd, HWND_TOPMOST, monRect.left + want[i].left, monRect.top + want[i].top, w, h,
                         SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOOWNERZORDER);
            b.visible = true;
        }
        barsShown = bars[0].visible || bars[1].visible;
        forceCopy = true;  // fetch what's under the bars at their new place
        Log("Layout: content [%d..%d] of %d", content.left, content.right, monW);
    }

    void HideBars() {
        if (barsShown) Log("Bars hidden");
        for (auto& b : bars)
            if (b.visible) { ShowWindow(b.hwnd, SW_HIDE); b.visible = false; }
        barsShown = false;
        layoutDirty = true;
    }

    void ReassertTopmost() {
        for (auto& b : bars)
            if (b.visible)
                SetWindowPos(b.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    // ------------------------------------------------------------------
    // Foreground analysis
    FgKind Classify(HWND h, RECT& out) {
        if (!h || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h)) return FG_NONE;
        if (MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != hmon) return FG_OTHER;
        if (IsShellWindow(h)) return FG_NONE;
        RECT r;
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(h, &r);
        const RECT& m = monRect;
        LONG st = GetWindowLongW(h, GWL_STYLE);
        bool captioned = (st & WS_CAPTION) == WS_CAPTION;
        if (r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom) {
            // With an auto-hide taskbar, a plain maximized window covers the whole monitor too.
            // Real fullscreen (borderless games, browser video) always drops the title bar.
            if (captioned && IsZoomed(h)) return FG_NONE;
            out = {0, 0, monW, monH};
            return FG_FULL;
        }
        if (!captioned && r.top <= m.top + 1 && r.bottom >= m.bottom - 1) {
            RECT c{std::max(r.left, m.left) - m.left, 0, std::min(r.right, m.right) - m.left, monH};
            int w = c.right - c.left;
            if (w >= monW / 4 && w < monW - 2) { out = c; return FG_PARTIAL; }
        }
        return FG_NONE;
    }

    void UpdateActivation() {
        if (!output) { fgKind = FG_NONE; return; }
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        if (fg && pid == GetCurrentProcessId()) return;  // our own menu: keep state
        RECT r{};
        FgKind k = Classify(fg, r);
        if (k == FG_OTHER || !fg) {
            // Focus on another display: keep following the previous game window
            k = FG_NONE;
            if (tracked) {
                RECT r2;
                FgKind k2 = Classify(tracked, r2);
                if (k2 == FG_FULL || k2 == FG_PARTIAL) { k = k2; r = r2; fg = tracked; }
            }
        }
        if (k == FG_FULL || k == FG_PARTIAL) {
            tracked = fg;
            if (fg != detHwnd) { detHwnd = fg; detW = monW; pendCount = 0; lastSampleValid = false; }
        } else {
            tracked = nullptr;
        }
        if (S.alwaysOn && k == FG_NONE) {
            k = FG_FULL; r = {0, 0, monW, monH};
            if (detHwnd != nullptr) { detHwnd = nullptr; detW = monW; pendCount = 0; lastSampleValid = false; }
        }
        if (k != fgKind) Log("Foreground: %s", k == FG_FULL ? "fullscreen" : k == FG_PARTIAL ? "borderless window" : "none");
        fgKind = k; fgRect = r;
    }

    bool ComputeTarget(RECT& t) {
        if (fgKind == FG_PARTIAL) { t = fgRect; return true; }
        int w;
        if (S.mode != 0) { w = (int)std::lround(monH * kModeRatios[S.mode]); w &= ~1; }
        else w = detW;
        if (w <= 0 || w >= monW - 2) return false;
        int x0 = (monW - w) / 2;
        t = {x0, 0, x0 + w, monH};
        return true;
    }

    // ------------------------------------------------------------------
    // Black bar detection (reads back a few rows of the desktop)
    void QueueDetect(ID3D11Texture2D* desk) {
        D3D11_TEXTURE2D_DESC dd; desk->GetDesc(&dd);
        if (!staging) {
            D3D11_TEXTURE2D_DESC td{};
            td.Width = dd.Width; td.Height = kDetectRows; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = dd.Format; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_STAGING;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &staging))) return;
        }
        D3D11_TEXTURE2D_DESC sdsc; staging->GetDesc(&sdsc);
        if (sdsc.Width != dd.Width || sdsc.Format != dd.Format) { staging.Reset(); return; }
        for (int r = 0; r < kDetectRows; r++) {
            UINT y = dd.Height * (r + 1) / (kDetectRows + 1);
            D3D11_BOX b{0, y, 0, dd.Width, y + 1, 1};
            ctx->CopySubresourceRegion(staging.Get(), 0, 0, r, 0, desk, 0, &b);
        }
        ctx->Flush();  // submit the copy, otherwise Map(DO_NOT_WAIT) may keep failing
        stagingPending = true;
    }

    void ReadDetect() {
        D3D11_MAPPED_SUBRESOURCE m;
        HRESULT hr = ctx->Map(staging.Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
        stagingPending = false;
        if (FAILED(hr)) return;
        D3D11_TEXTURE2D_DESC sd; staging->GetDesc(&sd);
        const int W = (int)sd.Width, thr = S.blackThreshold;
        auto lit = [&](int x) {
            for (int r = 0; r < kDetectRows; r++) {
                const BYTE* p = (const BYTE*)m.pData + r * m.RowPitch + x * 4;
                if (p[0] > thr || p[1] > thr || p[2] > thr) return true;
            }
            return false;
        };
        int L = -1, R = -1;
        for (int x = 0; x < W; x++) if (lit(x)) { L = x; break; }
        if (L >= 0) for (int x = W - 1; x >= L; x--) if (lit(x)) { R = x + 1; break; }
        ctx->Unmap(staging.Get(), 0);
        if (L < 0) { lastSampleValid = false; return; }  // fully black image: change nothing
        lastL = L; lastR = R; lastSampleValid = true; lastSampleTime = Now();
        FeedDetection(L, R);
    }

    void FeedDetection(int L, int R) {
        const int W = monW;
        int half = std::max(W / 2 - L, R - W / 2);
        int need = std::min(W, 2 * half);
        int target = W;
        for (double ar : kStdRatios) {  // smallest standard ratio containing all visible content
            int sw = (int)std::lround(monH * ar);
            if (sw < W - 8 && sw + 4 >= need) { target = sw; break; }
        }
        bool exact = target < W && std::abs((R - L) - target) <= 6 && std::abs(L - (W - R)) <= 6;
        if (target > detW) {
            // Content spills out: grow quickly (2 samples)
            if (pendGrow && pendW == target) pendCount++; else { pendGrow = true; pendW = target; pendCount = 1; }
            if (pendCount >= 2) { detW = target; pendCount = 0; Log("Detect: grow -> %d", target); }
        } else if (target < detW && exact) {
            // Sharp edges exactly at a standard ratio: shrink after confirmation
            if (!pendGrow && pendW == target) pendCount++; else { pendGrow = false; pendW = target; pendCount = 1; }
            if (pendCount >= 4) { detW = target; pendCount = 0; Log("Detect: bars -> content %d", target); }
        } else {
            pendCount = 0;
        }
    }

    // ------------------------------------------------------------------
    void Run() {
        double lastAct = -1, lastTop = 0, lastDetectQ = 0, lastRender = 0, lastChange = -100;
        double inactiveSince = Now(), lastPick = 0;
        bool timerHi = false;
        for (;;) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { if (timerHi) timeEndPeriod(1); return; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            double now = Now();
            if (displayChanged) {
                displayChanged = false;
                ResetGpu(); adapter.Reset(); output.Reset(); factory.Reset();
                SetRectEmpty(&monRect);
                PickOutput(); lastPick = now;
            }
            if (!output && now - lastPick > 2.0) { PickOutput(); lastPick = now; }
            if (now - lastAct >= 0.1) { lastAct = now; UpdateActivation(); }

            bool active = S.enabled && fgKind != FG_NONE && output;
            if (!active) {
                if (barsShown) HideBars();
                if (pokeShown) Poke();
                if (dup) dup.Reset();
                if (timerHi) { timeEndPeriod(1); timerHi = false; }
                if (dev && now - inactiveSince > 15.0) { ResetGpu(); Log("Idle: GPU released"); }
                WaitMsg(100);
                continue;
            }
            inactiveSince = now;
            if (!dev && !InitGpu()) { WaitMsg(1000); continue; }
            if (!dup && !InitDup()) { WaitMsg(250); continue; }
            if (!timerHi) { timeBeginPeriod(1); timerHi = true; }

            RECT tgt;
            bool want = ComputeTarget(tgt);
            if (want) {
                if (!EqualRect(&tgt, &content)) {
                    int w = tgt.right - tgt.left, h = tgt.bottom - tgt.top;
                    if ((w != contentW || h != contentH) && !AllocContent(w, h)) { ResetGpu(); WaitMsg(500); continue; }
                    content = tgt;
                    forceCopy = true; layoutDirty = true;
                }
            } else if (!IsRectEmpty(&content)) {
                HideBars();
                SetRectEmpty(&content);
                haveNear = false; resetTemporal = true; pendingProcess = false;
            }

            const double interval = 1.0 / S.maxFps;
            const double tau = S.smoothingMs / 1000.0;
            const double settle = std::max(0.05, tau * 6.0);
            bool needRender = want && (pendingProcess || (haveNear && (redraw || now - lastChange < settle)));
            bool detectWanted = fgKind == FG_FULL && S.mode == 0 && (excludeOk || !barsShown);

            bool needImage = !dupHasImage || (want && forceCopy);
            if (needImage && now - lastFrameTime > 0.1 && now - lastPoke > 0.15) { Poke(); lastPoke = now; }
            else if (!needImage && pokeShown) Poke();

            DWORD timeout = 40;
            if (needRender) {
                double due = lastRender + interval;
                timeout = now >= due ? 0 : (DWORD)std::ceil((due - now) * 1000.0);
            }
            DXGI_OUTDUPL_FRAME_INFO fi{};
            ComPtr<IDXGIResource> res;
            HRESULT hr = dup->AcquireNextFrame(timeout, &fi, &res);
            stLoops++;
            if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            } else if (FAILED(hr)) {
                Log("AcquireNextFrame 0x%08X", (unsigned)hr);
                dup.Reset();
                if (hr != DXGI_ERROR_ACCESS_LOST) ResetGpu();
                WaitMsg(50);
                continue;
            } else {
                ComPtr<ID3D11Texture2D> desk;
                res.As(&desk);
                now = Now();
                stFrames++;
                lastFrameTime = now;
                if (fi.LastPresentTime.QuadPart != 0) dupHasImage = true;  // the first frame is often blank
                if (desk && dupHasImage) {
                    if (want && contentTex) {
                        bool dContent, dBars;
                        FrameDirty(fi, dContent, dBars);
                        if (forceCopy || dContent) {
                            stDirty++;
                            CopyContent(desk.Get());
                            pendingProcess = true;
                        }
                        // The app's own drawing under the bars (player controls...). Also refresh it when the
                        // game area changes (YouTube's progress bar crosses the video) and for a short while
                        // after a real change, so the end of fade animations isn't missed.
                        if (dBars) lastUiChange = now;
                        if (excludeOk && barsShown && (forceCopy || dBars || dContent || now - lastUiChange < 0.5)) {
                            stBarDirty++;
                            CopyBarsUI(desk.Get());
                            redraw = true;
                        }
                        forceCopy = false;
                    }
                    if (detectWanted && !stagingPending && now - lastDetectQ >= 0.2) { QueueDetect(desk.Get()); lastDetectQ = now; }
                }
                dup->ReleaseFrame();
            }
            if (stagingPending) ReadDetect();
            else if (detectWanted && hr == DXGI_ERROR_WAIT_TIMEOUT && pendCount > 0 && lastSampleValid &&
                     now - lastSampleTime >= 0.2) {
                // Screen unchanged since the last sample: it is still valid for confirmation
                lastSampleTime = now;
                FeedDetection(lastL, lastR);
            }

            now = Now();
            if (want && (pendingProcess || (haveNear && (redraw || now - lastChange < settle))) &&
                now >= lastRender + interval - 0.001) {
                if (pendingProcess) { ProcessNear(); pendingProcess = false; haveNear = true; lastChange = now; }
                if (haveNear) {
                    if (layoutDirty) ApplyLayout();
                    double dt = std::min(0.1, now - lastRender);
                    if (!RenderBars(dt, tau)) { ResetGpu(); continue; }
                    redraw = false;
                    lastRender = now;
                    stRenders++;
                }
            }
            if (barsShown && now - lastTop > 1.0) { lastTop = now; ReassertTopmost(); }
            if (S.debugLog && now - statT >= 2.0) {
                Log("stats/2s: loops=%d frames=%d dirty=%d barDirty=%d renders=%d | want=%d pend=%d redraw=%d haveNear=%d force=%d shown=%d",
                    stLoops, stFrames, stDirty, stBarDirty, stRenders, (int)want, (int)pendingProcess, (int)redraw,
                    (int)haveNear, (int)forceCopy, (int)barsShown);
                statT = now; stLoops = stFrames = stDirty = stBarDirty = stRenders = 0;
            }
        }
    }

    // ------------------------------------------------------------------
    // Tray / menu
    void FillTip() {
        swprintf_s(nid.szTip, L"UltraAmbient — %s", S.enabled ? T(L"on", L"actif") : T(L"paused", L"en pause"));
    }
    void UpdateTip() {
        FillTip();
        nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
    void AddTray() {
        nid = {};
        nid.cbSize = sizeof nid; nid.hWnd = msgWnd; nid.uID = 1;
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_TRAY; nid.hIcon = iconSmall;
        FillTip();
        Shell_NotifyIconW(NIM_ADD, &nid);
    }
    void Balloon(const wchar_t* title, const wchar_t* text) {
        nid.uFlags = NIF_INFO;
        wcscpy_s(nid.szInfoTitle, title);
        wcscpy_s(nid.szInfo, text);
        nid.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    enum {
        ID_ENABLE = 100, ID_ALWAYS, ID_STARTUP, ID_OPENINI, ID_RELOAD, ID_QUIT,
        ID_MODE = 200, ID_INT = 300, ID_SAT = 350, ID_REACT = 400, ID_DEPTH = 500, ID_FADE = 600,
        ID_FPS = 700, ID_MON = 800, ID_LANG = 900
    };
    static constexpr int kInt[] = {50, 75, 100, 125, 150, 200};
    static constexpr int kSat[] = {80, 100, 115, 135, 160};
    static constexpr int kReact[] = {15, 40, 80, 180};
    static constexpr int kDepth[] = {10, 22, 35, 50};
    static constexpr int kFade[] = {0, 30, 55, 80};
    static constexpr int kFps[] = {30, 60, 120, 144, 240};

    void ShowMenu() {
        HMENU m = CreatePopupMenu();
        auto chk = [](bool b) { return MF_STRING | (b ? MF_CHECKED : MF_UNCHECKED); };
        AppendMenuW(m, chk(S.enabled), ID_ENABLE, T(L"Enabled\tCtrl+Alt+F12", L"Activé\tCtrl+Alt+F12"));
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);

        HMENU mm = CreatePopupMenu();
        const wchar_t* modes[] = {T(L"Auto (detect)", L"Auto (détection)"), L"16:9", L"16:10", L"4:3", L"21:9"};
        for (int i = 0; i < 5; i++) AppendMenuW(mm, chk(S.mode == i), ID_MODE + i, modes[i]);
        AppendMenuW(m, MF_POPUP, (UINT_PTR)mm, T(L"Game aspect ratio", L"Format du jeu"));

        auto sub = [&](const wchar_t* title, int base, const int* vals, const wchar_t* const* labels, int n, int cur) {
            HMENU s = CreatePopupMenu();
            for (int i = 0; i < n; i++) AppendMenuW(s, chk(vals[i] == cur), base + i, labels[i]);
            AppendMenuW(m, MF_POPUP, (UINT_PTR)s, title);
        };
        const wchar_t* lInt[] = {L"50 %", L"75 %", L"100 %", L"125 %", L"150 %", L"200 %"};
        const wchar_t* lSat[] = {L"80 %", T(L"100 % (neutral)", L"100 % (neutre)"), L"115 %", L"135 %", L"160 %"};
        const wchar_t* lReact[] = {T(L"Instant", L"Instantanée"), T(L"Fast", L"Rapide"), T(L"Normal", L"Normale"),
                                   T(L"Smooth", L"Douce")};
        const wchar_t* lDepth[] = {T(L"Short", L"Courte"), T(L"Medium", L"Moyenne"), T(L"Wide", L"Large"),
                                   T(L"Very wide", L"Très large")};
        const wchar_t* lFade[] = {T(L"None", L"Aucun"), T(L"Light", L"Léger"), T(L"Medium", L"Moyen"),
                                  T(L"Strong", L"Fort")};
        const wchar_t* lFps[] = {L"30 FPS", L"60 FPS", L"120 FPS", L"144 FPS", L"240 FPS"};
        sub(T(L"Intensity", L"Intensité"), ID_INT, kInt, lInt, 6, S.intensity);
        sub(L"Saturation", ID_SAT, kSat, lSat, 5, S.saturation);
        sub(T(L"Responsiveness", L"Réactivité"), ID_REACT, kReact, lReact, 4, S.smoothingMs);
        sub(T(L"Glow spread", L"Étendue du reflet"), ID_DEPTH, kDepth, lDepth, 4, S.depth);
        sub(T(L"Fade to edges", L"Dégradé vers les bords"), ID_FADE, kFade, lFade, 4, S.fade);
        sub(T(L"Max update rate", L"Fréquence max"), ID_FPS, kFps, lFps, 5, S.maxFps);

        HMENU ms = CreatePopupMenu();
        AppendMenuW(ms, chk(S.monitor == 0), ID_MON, T(L"Auto (widest)", L"Auto (le plus large)"));
        {
            ComPtr<IDXGIFactory1> f;
            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) {
                auto outs = EnumOutputs(f.Get());
                for (int i = 0; i < (int)outs.size() && i < 16; i++) {
                    RECT r = outs[i].desc.DesktopCoordinates;
                    wchar_t t[128];
                    swprintf_s(t, L"%s %d — %ld×%ld", T(L"Display", L"Écran"), i + 1, r.right - r.left, r.bottom - r.top);
                    AppendMenuW(ms, chk(S.monitor == i + 1), ID_MON + 1 + i, t);
                }
            }
        }
        AppendMenuW(m, MF_POPUP, (UINT_PTR)ms, T(L"Display", L"Écran"));
        AppendMenuW(m, chk(S.alwaysOn), ID_ALWAYS,
                    T(L"Always on (even when not fullscreen)", L"Toujours actif (même hors plein écran)"));
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);

        HMENU ml = CreatePopupMenu();
        AppendMenuW(ml, chk(S.language == 0), ID_LANG + 0, T(L"Auto (Windows language)", L"Auto (langue de Windows)"));
        AppendMenuW(ml, chk(S.language == 1), ID_LANG + 1, L"English");
        AppendMenuW(ml, chk(S.language == 2), ID_LANG + 2, L"Français");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)ml, T(L"Language / Langue", L"Langue / Language"));
        AppendMenuW(m, chk(IsStartupEnabled()), ID_STARTUP, T(L"Start with Windows", L"Lancer au démarrage de Windows"));
        AppendMenuW(m, MF_STRING, ID_OPENINI, T(L"Open settings file", L"Ouvrir le fichier de paramètres"));
        AppendMenuW(m, MF_STRING, ID_RELOAD, T(L"Reload settings", L"Recharger les paramètres"));
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, ID_QUIT, T(L"Quit", L"Quitter"));

        POINT pt; GetCursorPos(&pt);
        SetForegroundWindow(msgWnd);
        UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, msgWnd, nullptr);
        PostMessageW(msgWnd, WM_NULL, 0, 0);
        DestroyMenu(m);
        if (cmd) HandleCmd(cmd);
    }

    void ToggleEnabled() {
        S.enabled = !S.enabled;
        SaveSettings(); UpdateTip();
    }

    void HandleCmd(UINT cmd) {
        bool monChanged = false;
        if (cmd == ID_ENABLE) { ToggleEnabled(); return; }
        else if (cmd == ID_ALWAYS) S.alwaysOn = !S.alwaysOn;
        else if (cmd == ID_STARTUP) { SetStartup(!IsStartupEnabled()); return; }
        else if (cmd == ID_OPENINI) { ShellExecuteW(nullptr, L"open", g_ini.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
        else if (cmd == ID_RELOAD) { int oldMon = S.monitor; LoadSettings(); ApplyLanguage(); monChanged = oldMon != S.monitor; UpdateTip(); }
        else if (cmd == ID_QUIT) { DestroyWindow(msgWnd); return; }
        else if (cmd >= ID_LANG && cmd < ID_LANG + 3) { S.language = cmd - ID_LANG; ApplyLanguage(); UpdateTip(); }
        else if (cmd >= ID_MODE && cmd < ID_MODE + 5) { S.mode = cmd - ID_MODE; detW = monW; pendCount = 0; lastSampleValid = false; }
        else if (cmd >= ID_INT && cmd < ID_INT + 6) S.intensity = kInt[cmd - ID_INT];
        else if (cmd >= ID_SAT && cmd < ID_SAT + 5) S.saturation = kSat[cmd - ID_SAT];
        else if (cmd >= ID_REACT && cmd < ID_REACT + 4) S.smoothingMs = kReact[cmd - ID_REACT];
        else if (cmd >= ID_DEPTH && cmd < ID_DEPTH + 4) S.depth = kDepth[cmd - ID_DEPTH];
        else if (cmd >= ID_FADE && cmd < ID_FADE + 4) S.fade = kFade[cmd - ID_FADE];
        else if (cmd >= ID_FPS && cmd < ID_FPS + 5) S.maxFps = kFps[cmd - ID_FPS];
        else if (cmd >= ID_MON && cmd < ID_MON + 17) { S.monitor = cmd - ID_MON; monChanged = true; }
        if (cmd != ID_RELOAD) SaveSettings();
        if (monChanged) displayChanged = true;
        redraw = true;
    }

    // ------------------------------------------------------------------
    static LRESULT CALLBACK MsgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK BarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

    bool Init(HINSTANCE hi, bool firstRun) {
        hinst = hi;
        int sm = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
        iconSmall = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, sm, sm, 0);
        iconBig = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE);
        if (!iconSmall) iconSmall = LoadIconW(nullptr, IDI_APPLICATION);

        WNDCLASSEXW wc{sizeof wc};
        wc.lpfnWndProc = MsgProc; wc.hInstance = hi; wc.lpszClassName = L"UltraAmbientMsg";
        wc.hIcon = iconBig; wc.hIconSm = iconSmall;
        RegisterClassExW(&wc);
        WNDCLASSEXW bc{sizeof bc};
        bc.lpfnWndProc = BarProc; bc.hInstance = hi; bc.lpszClassName = L"UltraAmbientBar";
        bc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); bc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&bc);
        WNDCLASSEXW pc{sizeof pc};
        pc.lpfnWndProc = DefWindowProcW; pc.hInstance = hi; pc.lpszClassName = L"UltraAmbientPoke";
        pc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
        RegisterClassExW(&pc);

        msgWnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"UltraAmbientMsg", L"UltraAmbient", WS_POPUP, 0, 0, 0, 0,
                                 nullptr, nullptr, hi, nullptr);
        if (!msgWnd) return false;
        excludeOk = S.excludeFromCapture != 0;
        for (auto& b : bars) {
            b.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                                     L"UltraAmbientBar", L"UltraAmbient", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, hi, nullptr);
            if (!b.hwnd) return false;
            SetLayeredWindowAttributes(b.hwnd, 0, 255, LWA_ALPHA);
            if (S.excludeFromCapture && !SetWindowDisplayAffinity(b.hwnd, WDA_EXCLUDEFROMCAPTURE)) excludeOk = false;
        }
        if (S.excludeFromCapture && !excludeOk) Log("WDA_EXCLUDEFROMCAPTURE unsupported (Windows 10 2004+ needed)");
        pokeWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
                                  L"UltraAmbientPoke", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hi, nullptr);
        if (pokeWnd) SetLayeredWindowAttributes(pokeWnd, 0, 1, LWA_ALPHA);

        taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");
        AddTray();
        if (!RegisterHotKey(msgWnd, HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_F12)) Log("Hotkey unavailable");
        if (firstRun)
            Balloon(T(L"UltraAmbient is running", L"UltraAmbient est lancé"),
                    T(L"It turns on automatically for fullscreen games (borderless windowed mode). "
                      L"Right-click the icon for settings, Ctrl+Alt+F12 to toggle.",
                      L"Il s'active automatiquement sur les jeux plein écran (mode fenêtré sans bordure). "
                      L"Clic droit sur l'icône pour les réglages, Ctrl+Alt+F12 pour activer/désactiver."));
        PickOutput();
        return true;
    }

    void Shutdown() {
        Shell_NotifyIconW(NIM_DELETE, &nid);
        ResetGpu();
        for (auto& b : bars) if (b.hwnd) DestroyWindow(b.hwnd);
    }
};

static App g_app;

LRESULT CALLBACK App::MsgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    App& a = g_app;
    if (a.taskbarCreatedMsg && msg == a.taskbarCreatedMsg) { a.AddTray(); return 0; }
    switch (msg) {
    case WM_TRAY:
        if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) a.ShowMenu();
        else if (lp == WM_LBUTTONDBLCLK) a.ToggleEnabled();
        return 0;
    case WM_HOTKEY:
        if (wp == HOTKEY_TOGGLE) a.ToggleEnabled();
        return 0;
    case WM_DISPLAYCHANGE:
        a.displayChanged = true;
        return 0;
    case WM_ENDSESSION:
        if (wp) a.Shutdown();
        return 0;
    case WM_DESTROY:
        UnregisterHotKey(h, HOTKEY_TOGGLE);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

LRESULT CALLBACK App::BarProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); g_app.redraw = true; return 0; }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    InitPaths();
    bool existed = LoadSettings();
    ApplyLanguage();

    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\UltraAmbient_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr,
                    T(L"UltraAmbient is already running (icon in the notification area).",
                      L"UltraAmbient est déjà lancé (icône dans la zone de notification)."),
                    L"UltraAmbient", MB_ICONINFORMATION);
        return 0;
    }

    // Opt out of background power throttling (keeps the glow responsive)
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);

    Log("---- UltraAmbient start ----");
    if (!g_app.Init(hi, !existed)) {
        MessageBoxW(nullptr, T(L"UltraAmbient failed to initialize.", L"Impossible d'initialiser UltraAmbient."),
                    L"UltraAmbient", MB_ICONERROR);
        return 1;
    }
    g_app.Run();
    g_app.Shutdown();
    if (mtx) CloseHandle(mtx);
    return 0;
}
