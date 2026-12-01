#include "engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

bool Capture::Init(int outputIndex, ID3D11Device *dev)
{
    Microsoft::WRL::ComPtr<IDXGIDevice>  dxgiDev;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    Microsoft::WRL::ComPtr<IDXGIOutput>  output;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output1;
    DXGI_OUTDUPL_DESC desc;
    D3D11_TEXTURE2D_DESC td;

    m_dev = dev;
    m_dev->GetImmediateContext(&m_ctx);

    if (FAILED(m_dev.As(&dxgiDev))) return false;
    if (FAILED(dxgiDev->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->EnumOutputs((UINT)outputIndex, &output))) return false;
    if (FAILED(output.As(&output1))) return false;
    if (FAILED(output1->DuplicateOutput(m_dev.Get(), &m_dup))) return false;

    ZeroMemory(&desc, sizeof(desc));
    m_dup->GetDesc(&desc);
    m_w = (int)desc.ModeDesc.Width;
    m_h = (int)desc.ModeDesc.Height;

    ZeroMemory(&td, sizeof(td));
    td.Width  = (UINT)m_w;
    td.Height = (UINT)m_h;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    return SUCCEEDED(m_dev->CreateTexture2D(&td, nullptr, &m_staging));
}

bool Capture::Next(std::vector<uint8_t> &rgba, int &w, int &h)
{
    DXGI_OUTDUPL_FRAME_INFO info;
    Microsoft::WRL::ComPtr<IDXGIResource> res;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    D3D11_MAPPED_SUBRESOURCE map;
    HRESULT hr;
    int y;

    if (!m_dup) return false;

    ZeroMemory(&info, sizeof(info));
    hr = m_dup->AcquireNextFrame(0, &info, &res);

    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        if (!m_haveFrame) return false;
        w = m_w;
        h = m_h;
        return !rgba.empty();
    }
    if (FAILED(hr)) return false;

    res.As(&tex);
    m_ctx->CopyResource(m_staging.Get(), tex.Get());
    m_dup->ReleaseFrame();

    ZeroMemory(&map, sizeof(map));
    if (FAILED(m_ctx->Map(m_staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;

    rgba.resize((size_t)m_w * m_h * 4);
    for (y = 0; y < m_h; ++y)
        memcpy(rgba.data() + (size_t)y * m_w * 4,
               (uint8_t *)map.pData + (size_t)y * map.RowPitch,
               (size_t)m_w * 4);

    m_ctx->Unmap(m_staging.Get(), 0);
    w = m_w;
    h = m_h;
    m_haveFrame = true;
    return true;
}

void Capture::Shutdown()
{
    m_dup.Reset();
    m_staging.Reset();
}

struct Detector::Impl { std::vector<uint8_t> prev; };

static inline float Satur(uint8_t r, uint8_t g, uint8_t b)
{
    int mx = (int)r > (int)g ? ((int)r > (int)b ? (int)r : (int)b)
                             : ((int)g > (int)b ? (int)g : (int)b);
    int mn = (int)r < (int)g ? ((int)r < (int)b ? (int)r : (int)b)
                             : ((int)g < (int)b ? (int)g : (int)b);
    return mx == 0 ? 0.0f : (float)(mx - mn) / (float)mx;
}

bool Detector::Init(const std::string &modelPath, ID3D11Device *dev)
{
    FILE *f;

    (void)dev;
    if (!m_impl) m_impl = new Impl();

    f = fopen(modelPath.c_str(), "rb");
    if (f) { fclose(f); m_hasModel = true; }
    else   { m_hasModel = false; }
    return true;
}

void Detector::Detect(const std::vector<uint8_t> &rgba, int w, int h, bool useMotion,
                      std::vector<Detected> &out)
{
    const int   step = 4;
    const float ccx = w * 0.5f, ccy = h * 0.5f;
    bool havePrev;
    int y, x;
    size_t m;

    struct Blob { int x, y, n; };
    std::vector<Blob> blobs;

    out.clear();
    if (rgba.empty() || w < 8 || h < 8) return;
    if (!m_impl) m_impl = new Impl();

    havePrev = useMotion && m_impl->prev.size() == rgba.size();

    for (y = h / 6; y < h * 5 / 6; y += step) {
        for (x = w / 6; x < w * 5 / 6; x += step) {
            const uint8_t *p = &rgba[((size_t)y * w + x) * 4];
            uint8_t b = p[0], g = p[1], r = p[2];
            float sat = Satur(r, g, b);
            int   lum = (r + g + b) / 3;
            bool  merged = false;

            if (sat < 0.35f || lum < 45) continue;
            if (g > r + 30 && g > b + 30) continue;

            if (havePrev) {
                const uint8_t *q = &m_impl->prev[((size_t)y * w + x) * 4];
                int d = abs((int)q[0] - (int)b) + abs((int)q[1] - (int)g) + abs((int)q[2] - (int)r);
                if (d < 45) continue;
            }

            for (m = 0; m < blobs.size(); ++m) {
                if (abs(blobs[m].x - x) < step * 5 && abs(blobs[m].y - y) < step * 5) {
                    blobs[m].x = (blobs[m].x * blobs[m].n + x) / (blobs[m].n + 1);
                    blobs[m].y = (blobs[m].y * blobs[m].n + y) / (blobs[m].n + 1);
                    blobs[m].n++;
                    merged = true;
                    break;
                }
            }
            if (!merged) { Blob bl; bl.x = x; bl.y = y; bl.n = 1; blobs.push_back(bl); }
        }
    }

    for (m = 0; m < blobs.size(); ++m) {
        Detected d;
        float dx, dy;

        if (blobs[m].n < 12) continue;

        d.x = (float)blobs[m].x;
        d.y = (float)blobs[m].y - 20.0f;
        d.w = 30.0f;
        d.h = 60.0f;
        d.score = (float)blobs[m].n / 100.0f;

        dx = d.x - ccx;
        dy = d.y - ccy;
        if (dx * dx + dy * dy > 0.0f) out.push_back(d);
    }

    m_impl->prev = rgba;
}
