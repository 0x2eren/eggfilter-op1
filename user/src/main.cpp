#include <windows.h>
#include <cstdio>
#include <cmath>
#include <string>
#include <vector>
#include "config.hpp"
#include "engine.hpp"
#include "bridge.hpp"

static Settings g_cfg; static bool g_aimHot=true, g_rcsHot=true, g_running=true;

static inline bool best_exists(float x, float y) { return x!=0.0f || y!=0.0f; }

static void OnHotkey(int id) {
    switch(id) { case 1: g_aimHot=!g_aimHot; break; case 2: g_rcsHot=!g_rcsHot; break;
    case 3: LoadSettings("config.json", g_cfg); break; case 4: g_running=false; break; }
}

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int)
{
    LoadSettings("config.json", g_cfg);
    if (g_cfg.recoil.empty()) DefaultRecoil(g_cfg);
    ID3D11Device* dev=nullptr; ID3D11DeviceContext* ctx=nullptr; D3D_FEATURE_LEVEL fl;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,flags,nullptr,0,D3D11_SDK_VERSION,&dev,&fl,&ctx))) return 1;
    Capture cap; if (!cap.Init(g_cfg.capture_index, dev)) return 1;
    Detector det; det.Init("model/yolov8n.onnx", dev);
    Bridge bridge; bridge.Open();
    RegisterHotKey(nullptr,1,0,VK_F1); RegisterHotKey(nullptr,2,0,VK_F2);
    RegisterHotKey(nullptr,3,0,VK_F3); RegisterHotKey(nullptr,4,0,VK_END);
    std::vector<uint8_t> frame; std::vector<Detected> hits; EGG_STATE state{};
    state.magic=EGG_STATE_MAGIC; state.report_id=1; state.btn_off=0; state.x_off=1; state.y_off=3;
    LARGE_INTEGER freq,t0,t1; QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&t0);
    int frames=0;
    MSG msg;
    while (g_running) {
        while (PeekMessage(&msg,nullptr,0,0,PM_REMOVE)) { if (msg.message==WM_HOTKEY) OnHotkey((int)msg.wParam); }
        int w=0,h=0; if (!cap.Next(frame,w,h)) { Sleep(1); continue; }
        const bool wantAim = g_aimHot && g_cfg.aim_enabled && (GetAsyncKeyState(g_cfg.aim_button)&0x8000)!=0;
        float errX=0.0f, errY=0.0f;
        if (wantAim) {
            det.Detect(frame,w,h,true,hits);
            const float cx=w*0.5f, cy=h*0.5f, maxR=g_cfg.fov_px;
            float bestD=maxR*maxR; const Detected* best=nullptr;
            for (auto& d : hits) { float dx=d.x-cx, dy=d.y-cy; float dd=dx*dx+dy*dy; if (dd<bestD) { bestD=dd; best=&d; } }
            if (best) { errX=best->x-cx; errY=best->y-cy; }
        }
        float ccx=0.0f, ccy=0.0f;
        PixelsToCounts(errX,errY,w,g_cfg.game,ccx,ccy);
        state.seq++;
        state.aim_px_x=errX; state.aim_px_y=errY;
        state.counts_per_px_x = (fabsf(errX)>0.01f)?(ccx/errX):0.055f;
        state.counts_per_px_y = (fabsf(errY)>0.01f)?(ccy/errY):0.055f;
        state.aim_speed=g_cfg.aim_speed; state.aim_min_step=g_cfg.aim_min_step;
        state.aim_max_step=g_cfg.aim_max_step; state.aim_deadzone_px=g_cfg.deadzone_px;
        state.jitter=g_cfg.jitter;
        state.aim_enabled = (wantAim && best_exists(errX,errY)) ? 1u : 0u;
        state.rcs_enabled = (g_rcsHot && g_cfg.rcs_enabled) ? 1u : 0u;
        state.rcs_scale=g_cfg.rcs_scale; state.rcs_interval_ms=g_cfg.rcs_interval;
        state.rcs_shots=(uint32_t)min(g_cfg.recoil.size(),(size_t)EGG_MAX_SHOTS);
        for (uint32_t i=0;i<state.rcs_shots;++i) { state.rcs_table[i].x=g_cfg.recoil[i].x; state.rcs_table[i].y=g_cfg.recoil[i].y; }
        bridge.Push(state);
        ++frames; QueryPerformanceCounter(&t1);
        if (t1.QuadPart-t0.QuadPart > freq.QuadPart) { frames=0; t0=t1; }
    }
    UnregisterHotKey(nullptr,1); UnregisterHotKey(nullptr,2); UnregisterHotKey(nullptr,3); UnregisterHotKey(nullptr,4);
    bridge.Close(); cap.Shutdown(); ctx->Release(); dev->Release();
    return 0;
}
