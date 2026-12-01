#include "engine.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

bool Capture::Init(int outputIndex, ID3D11Device* dev)
{
    m_dev = dev; m_dev->GetImmediateContext(&m_ctx);
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDev;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output1;
    if (FAILED(m_dev.As(&dxgiDev))) return false;
    if (FAILED(dxgiDev->GetAdapter(&adapter))) return false;
    if (FAILED(adapter->EnumOutputs(outputIndex, &output))) return false;
    if (FAILED(output.As(&output1))) return false;
    if (FAILED(output1->DuplicateOutput(m_dev.Get(), &m_dup))) return false;
    DXGI_OUTDUPL_DESC desc{}; m_dup->GetDesc(&desc);
    m_w=(int)desc.ModeDesc.Width; m_h=(int)desc.ModeDesc.Height;
    D3D11_TEXTURE2D_DESC td{}; td.Width=m_w; td.Height=m_h; td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    td.MipLevels=1; td.ArraySize=1; td.SampleDesc.Count=1; td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    return SUCCEEDED(m_dev->CreateTexture2D(&td,nullptr,&m_staging));
}

bool Capture::Next(std::vector<uint8_t>& rgba, int& w, int& h)
{
    if (!m_dup) return false;
    DXGI_OUTDUPL_FRAME_INFO info{};
    Microsoft::WRL::ComPtr<IDXGIResource> res;
    HRESULT hr = m_dup->AcquireNextFrame(0,&info,&res);
    if (hr==DXGI_ERROR_WAIT_TIMEOUT) { if(!m_haveFrame) return false; w=m_w; h=m_h; return !rgba.empty(); }
    if (FAILED(hr)) return false;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex; res.As(&tex);
    m_ctx->CopyResource(m_staging.Get(), tex.Get());
    m_dup->ReleaseFrame();
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(m_ctx->Map(m_staging.Get(),0,D3D11_MAP_READ,0,&map))) return false;
    rgba.resize((size_t)m_w*m_h*4);
    for (int y=0;y<m_h;++y)
        memcpy(rgba.data()+(size_t)y*m_w*4, (uint8_t*)map.pData+(size_t)y*map.RowPitch, (size_t)m_w*4);
    m_ctx->Unmap(m_staging.Get(),0);
    w=m_w; h=m_h; m_haveFrame=true;
    return true;
}

void Capture::Shutdown() { m_dup.Reset(); m_staging.Reset(); }

struct Detector::Impl { std::vector<uint8_t> motion; };

static inline float Satur(uint8_t r, uint8_t g, uint8_t b)
{ int mx=std::max({r,g,b}); int mn=std::min({r,g,b}); return mx==0?0.0f:(float)(mx-mn)/(float)mx; }

bool Detector::Init(const std::string& modelPath, ID3D11Device* dev)
{
    m_impl = new Impl(); (void)dev;
    FILE* f = fopen(modelPath.c_str(), "rb");
    if (!f) { m_hasModel=false; return true; }
    fclose(f);
#ifdef EGG_HAVE_ORT
    m_hasModel=true;
#else
    m_hasModel=false;
#endif
    return true;
}

void Detector::Detect(const std::vector<uint8_t>& rgba, int w, int h, bool useMotion, std::vector<Detected>& out)
{
    out.clear();
    if (rgba.empty()) return;
    static std::vector<uint8_t> prev;
    const int step=4;
    const float cx=w*0.5f, cy=h*0.5f;
    struct Blob { int x,y,n; };
    std::vector<Blob> blobs;
    for (int y=h/6;y<h*5/6;y+=step) for (int x=w/6;x<w*5/6;x+=step) {
        const uint8_t* p=&rgba[((size_t)y*w+x)*4];
        uint8_t b=p[0], g=p[1], r=p[2];
        float sat=Satur(r,g,b); int lum=(r+g+b)/3;
        if (sat<0.35f || lum<45) continue;
        if (g>r+30 && g>b+30) continue;
        if (useMotion && !prev.empty()) {
            const uint8_t* q=&prev[((size_t)y*w+x)*4];
            int d=abs(q[0]-b)+abs(q[1]-g)+abs(q[2]-r);
            if (d<45) continue;
        }
        Blob bl{x,y,1}; bool merged=false;
        for (auto& m : blobs) if (abs(m.x-x)<step*5 && abs(m.y-y)<step*5) {
            m.x=(m.x*m.n+x)/(m.n+1); m.y=(m.y*m.n+y)/(m.n+1); m.n++; merged=true; break;
        }
        if (!merged) blobs.push_back(bl);
    }
    for (auto& bl : blobs) {
        if (bl.n<12) continue;
        Detected d; d.x=(float)bl.x; d.y=(float)bl.y; d.w=30; d.h=60; d.score=(float)bl.n/100.0f;
        d.y-=20.0f; out.push_back(d);
    }
    prev = rgba;
}
