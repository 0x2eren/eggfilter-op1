#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "config.hpp"
#include "bridge.hpp"
#include "engine.hpp"

#pragma comment(lib, "winmm.lib")

static Settings  g_cfg;
static Bridge    g_bridge;
static bool      g_aim = false;
static bool      g_rcs = false;
static volatile LONG g_quit = 0;

static inline bool best_exists(float x, float y) { return x != 0.0f || y != 0.0f; }

static float EggRand(float lo, float hi)
{
    static unsigned int seed = 0x9E3779B9u;
    float t;

    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    t = (float)(seed & 0xFFFFFF) / (float)0xFFFFFF;
    return lo + t * (hi - lo);
}

static void ReloadConfig()
{
    Settings fresh;

    if (LoadSettings("config.json", fresh)) {
        g_cfg = fresh;
        printf("[cfg] reloaded: aim_speed=%.3f rcs_scale=%.2f shots=%d\n",
               g_cfg.aim_speed, g_cfg.rcs_scale, (int)g_cfg.recoil.size());
    } else {
        DefaultRecoil(g_cfg);
        EggSyncProfile(g_cfg);
        printf("[cfg] config.json missing, using defaults\n");
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    UNREFERENCED_PARAMETER(l);

    switch (m) {
    case WM_CLOSE:
        InterlockedExchange(&g_quit, 1);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    WNDCLASSEXW wc;
    HWND hwnd;
    Microsoft::WRL::ComPtr<ID3D11Device>        dev;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL lvl;
    Capture  cap;
    Detector det;
    EGG_STATE st;
    std::vector<uint8_t>  frame;
    std::vector<Detected> found;
    int fw = 0, fh = 0;
    const int loop_ms = 4;

    UNREFERENCED_PARAMETER(prev);
    UNREFERENCED_PARAMETER(cmd);
    UNREFERENCED_PARAMETER(show);

    SetProcessDPIAware();
    timeBeginPeriod(1);

    ReloadConfig();

    RegisterHotKey(nullptr, 1, 0, VK_F1);
    RegisterHotKey(nullptr, 2, 0, VK_F2);
    RegisterHotKey(nullptr, 3, 0, VK_F3);
    RegisterHotKey(nullptr, 4, 0, VK_END);

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.lpszClassName = L"EggEngineWnd";
    RegisterClassExW(&wc);
    hwnd = CreateWindowExW(0, L"EggEngineWnd", L"EggEngine", 0, 0, 0, 0, 0,
                           HWND_MESSAGE, nullptr, inst, nullptr);
    (void)hwnd;

    if (!g_bridge.Open())
        printf("[warn] filter device not open - is EggFilter.sys installed?\n");
    else
        printf("[ok] filter device open\n");

    ZeroMemory(&lvl, sizeof(lvl));
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                 nullptr, 0, D3D11_SDK_VERSION,
                                 &dev, &lvl, &ctx))) {
        printf("[fatal] D3D11 device creation failed\n");
        return 1;
    }

    if (!cap.Init(g_cfg.capture_index, dev.Get()))
        printf("[warn] capture init failed\n");
    det.Init("model.onnx", dev.Get());

    ZeroMemory(&st, sizeof(st));
    st.magic = EGG_STATE_MAGIC;
    st.x_off = 1;
    st.y_off = 3;
    st.btn_off = 0;

    while (!InterlockedCompareExchange(&g_quit, 0, 0)) {
        MSG msg;
        bool held;
        float cx, cy, px = 0.0f, py = 0.0f, cpx = 0.0f, cpy = 0.0f;

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_HOTKEY) {
                switch (msg.wParam) {
                case 1: g_aim = !g_aim; ReloadConfig();
                        printf("[key] aim %s\n", g_aim ? "ON" : "OFF"); break;
                case 2: g_rcs = !g_rcs;
                        printf("[key] rcs %s\n", g_rcs ? "ON" : "OFF"); break;
                case 3: ReloadConfig(); break;
                case 4: InterlockedExchange(&g_quit, 1); break;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        held = g_aim && ((GetAsyncKeyState(g_cfg.aim_button) & 0x8000) != 0);

        if (cap.Next(frame, fw, fh)) {
            size_t i;
            float best_d = 1e9f;
            Detected best;
            bool have = false;

            det.Detect(frame, fw, fh, true, found);

            cx = fw * 0.5f;
            cy = fh * 0.5f;

            for (i = 0; i < found.size(); ++i) {
                float dx = found[i].x - cx;
                float dy = found[i].y - cy;
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist > g_cfg.fov_px) continue;
                if (dist < best_d) { best_d = dist; best = found[i]; have = true; }
            }

            if (held && have) {
                px = best.x - cx;
                py = best.y - cy;
                if (fabsf(px) < g_cfg.deadzone_px) px = 0.0f;
                if (fabsf(py) < g_cfg.deadzone_px) py = 0.0f;
                if (best_exists(px, py)) {
                    px += EggRand(-g_cfg.jitter, g_cfg.jitter);
                    py += EggRand(-g_cfg.jitter, g_cfg.jitter);
                }
            }

            PixelsToCounts(px, py, fw, g_cfg.game, cpx, cpy);

            st.aim_px_x = cpx;
            st.aim_px_y = cpy;
            st.aim_speed       = g_cfg.aim_speed;
            st.aim_min_step    = g_cfg.aim_min_step;
            st.aim_max_step    = g_cfg.aim_max_step;
            st.aim_deadzone_px = g_cfg.deadzone_px;
            st.jitter          = g_cfg.jitter;
            st.aim_enabled     = (held && have && best_exists(px, py)) ? 1u : 0u;

            st.rcs_enabled     = g_rcs ? 1u : 0u;
            st.rcs_scale       = g_cfg.rcs_scale;
            st.rcs_interval_ms = g_cfg.rcs_interval;
            st.rcs_shots       = (egg_u32)std::min<size_t>(g_cfg.recoil.size(), EGG_MAX_SHOTS);
            for (egg_u32 k = 0; k < st.rcs_shots; ++k) {
                st.rcs_table[k].x = g_cfg.recoil[k].x;
                st.rcs_table[k].y = g_cfg.recoil[k].y;
            }

            ++st.seq;
            g_bridge.Push(st);
        }

        Sleep(loop_ms);
    }

    cap.Shutdown();
    g_bridge.Close();
    timeEndPeriod(1);
    return 0;
}
