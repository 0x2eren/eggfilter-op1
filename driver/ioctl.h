/* Shared ABI between EggFilter.sys and EggEngine.exe.
 * Compiles in both kernel and user mode.
 */
#pragma once

#ifdef _KERNEL_MODE
#include <ntddk.h>
typedef unsigned char      egg_u8;
typedef unsigned int       egg_u32;
typedef int                egg_i32;
#else
#include <windows.h>
#include <winioctl.h>
#include <stdint.h>
typedef uint8_t            egg_u8;
typedef uint32_t           egg_u32;
typedef int32_t            egg_i32;
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define EGG_STATE_MAGIC   0x45474753u
#define EGG_MAX_SHOTS     64
#define EGG_REPORT_MAX    64

#define EGG_DEVICE_NAME   L"\\Device\\EggFilter"
#define EGG_WIN32_NAME    L"\\\\.\\EggFilter"

#define EGG_IFACE_GUID { 0x7c1f1a58, 0x1d3e, 0x4e18, { 0x9a, 0x2b, 0x6f, 0x0c, 0x4d, 0x1e, 0x77, 0xa1 } }

#define EGG_IOCTL_SET_STATE  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define EGG_IOCTL_GET_STATS  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define EGG_IOCTL_PING       CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _EGG_SHOT { float x; float y; } EGG_SHOT;

typedef struct _EGG_STATE {
    egg_u32 magic;
    egg_u32 seq;

    float aim_px_x, aim_px_y;
    float counts_per_px_x, counts_per_px_y;

    float aim_speed, aim_min_step, aim_max_step, aim_deadzone_px, jitter;
    egg_u32 aim_enabled;

    egg_u32 rcs_enabled, rcs_shots;
    float rcs_scale, rcs_interval_ms;
    EGG_SHOT rcs_table[EGG_MAX_SHOTS];

    egg_u32 report_id, btn_off, x_off, y_off, invert_x, invert_y;
    egg_u32 reports_seen, reports_modified;
    egg_i32 last_applied_x, last_applied_y;
} EGG_STATE;

#ifdef __cplusplus
}
#endif
