#pragma once
#include <windows.h>
#include <cstdint>
#include "ioctl.h"

class Bridge {
public:
    bool Open();
    void Close();
    bool Ready() const { return m_h != INVALID_HANDLE_VALUE; }
    bool Push(EGG_STATE &s);
    bool Stats(EGG_STATE &out);
private:
    HANDLE m_h = INVALID_HANDLE_VALUE;
};
