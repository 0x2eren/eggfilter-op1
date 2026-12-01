#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdint>
#include <cmath>
#include <vector>
#include <string>
#include "config.hpp"

struct Detected { float x = 0, y = 0, w = 0, h = 0, score = 0; };

class Capture {
public:
    bool Init(int outputIndex, ID3D11Device *dev);
    bool Next(std::vector<uint8_t> &rgba, int &w, int &h);
    int  Width()  const { return m_w; }
    int  Height() const { return m_h; }
    void Shutdown();
private:
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> m_dup;
    Microsoft::WRL::ComPtr<ID3D11Device>           m_dev;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext>    m_ctx;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>        m_staging;
    int  m_w = 0, m_h = 0;
    bool m_haveFrame = false;
};

class Detector {
public:
    bool Init(const std::string &modelPath, ID3D11Device *dev);
    void Detect(const std::vector<uint8_t> &rgba, int w, int h, bool useMotion,
                std::vector<Detected> &out);
private:
    bool m_hasModel = false;
    struct Impl;
    Impl *m_impl = nullptr;
};

/* Screen pixels -> mouse counts.
 * counts_per_px = 1 / (px_per_deg * deg_per_count)
 */
inline void PixelsToCounts(float px_x, float px_y, int screenW, const GameProfile &g,
                           float &cx, float &cy)
{
    const float px_per_deg    = (float)screenW / (g.base_fov > 1.0f ? g.base_fov : 90.0f);
    const float deg_per_cnt   = (g.yaw > 0.0f ? g.yaw : 0.022f) *
                                (g.sens > 0.0f ? g.sens : 1.0f);
    const float counts_per_px = 1.0f / (px_per_deg * deg_per_cnt);

    cx = px_x * counts_per_px;
    cy = px_y * counts_per_px;
}
