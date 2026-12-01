#include "bridge.hpp"
#include <setupapi.h>
#include <cstdio>
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "hid.lib")

static std::wstring FindInterface()
{
    GUID guid = EGG_IFACE_GUID;
    HDEVINFO devs = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT|DIGCF_DEVICEINTERFACE);
    if (devs != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA did{}; did.cbSize=sizeof(did);
        for (DWORD i=0; SetupDiEnumDeviceInterfaces(devs,nullptr,&guid,i,&did); ++i) {
            DWORD need=0; SetupDiGetDeviceInterfaceDetailW(devs,&did,nullptr,0,&need,nullptr);
            if (need==0) continue;
            auto* detail=(PSP_DEVICE_INTERFACE_DETAIL_DATA_W)malloc(need);
            if (!detail) break;
            detail->cbSize=sizeof(*detail);
            if (SetupDiGetDeviceInterfaceDetailW(devs,&did,detail,need,nullptr,nullptr)) {
                std::wstring path=detail->DevicePath; free(detail);
                SetupDiDestroyDeviceInfoList(devs); return path;
            }
            free(detail);
        }
        SetupDiDestroyDeviceInfoList(devs);
    }
    return L"\\\\.\\EggFilter";
}

bool Bridge::Open()
{
    if (Ready()) return true;
    std::wstring path = FindInterface();
    m_h = CreateFileW(path.c_str(), GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (m_h==INVALID_HANDLE_VALUE)
        m_h = CreateFileW(EGG_WIN32_NAME, GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ|FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    return Ready();
}

void Bridge::Close() { if (Ready()) { CloseHandle(m_h); m_h=INVALID_HANDLE_VALUE; } }

bool Bridge::Push(EGG_STATE& s)
{
    if (!Ready()) return false;
    DWORD ret=0;
    return DeviceIoControl(m_h, EGG_IOCTL_SET_STATE, &s, sizeof(s), nullptr, 0, &ret, nullptr)!=0;
}

bool Bridge::Stats(EGG_STATE& out)
{
    if (!Ready()) return false;
    DWORD ret=0;
    return DeviceIoControl(m_h, EGG_IOCTL_GET_STATS, nullptr, 0, &out, sizeof(out), &ret, nullptr)!=0;
}
