#include "bridge.hpp"
#include <setupapi.h>
#include <cstdlib>
#include <string>

#pragma comment(lib, "setupapi.lib")

static std::wstring FindInterface()
{
    GUID guid = EGG_IFACE_GUID;
    HDEVINFO devs = SetupDiGetClassDevsW(&guid, nullptr, nullptr,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs != INVALID_HANDLE_VALUE) {
        SP_DEVICE_INTERFACE_DATA did;
        DWORD i;

        did.cbSize = sizeof(did);
        for (i = 0; SetupDiEnumDeviceInterfaces(devs, nullptr, &guid, i, &did); ++i) {
            DWORD need = 0;
            PSP_DEVICE_INTERFACE_DETAIL_DATA_W detail;

            SetupDiGetDeviceInterfaceDetailW(devs, &did, nullptr, 0, &need, nullptr);
            if (need == 0) continue;

            detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)malloc(need);
            if (!detail) break;
            detail->cbSize = sizeof(*detail);

            if (SetupDiGetDeviceInterfaceDetailW(devs, &did, detail, need, nullptr, nullptr)) {
                std::wstring path = detail->DevicePath;
                free(detail);
                SetupDiDestroyDeviceInfoList(devs);
                return path;
            }
            free(detail);
        }
        SetupDiDestroyDeviceInfoList(devs);
    }
    return EGG_WIN32_NAME;
}

bool Bridge::Open()
{
    std::wstring path;

    if (Ready()) return true;

    path = FindInterface();
    m_h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_EXISTING, 0, nullptr);

    if (m_h == INVALID_HANDLE_VALUE)
        m_h = CreateFileW(EGG_WIN32_NAME, GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, 0, nullptr);

    return Ready();
}

void Bridge::Close()
{
    if (Ready()) { CloseHandle(m_h); m_h = INVALID_HANDLE_VALUE; }
}

bool Bridge::Push(EGG_STATE &s)
{
    DWORD ret = 0;
    if (!Ready()) return false;
    return DeviceIoControl(m_h, EGG_IOCTL_SET_STATE, &s, sizeof(s),
                           nullptr, 0, &ret, nullptr) != 0;
}

bool Bridge::Stats(EGG_STATE &out)
{
    DWORD ret = 0;
    if (!Ready()) return false;
    return DeviceIoControl(m_h, EGG_IOCTL_GET_STATS, nullptr, 0,
                           &out, sizeof(out), &ret, nullptr) != 0;
}
