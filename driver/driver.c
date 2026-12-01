/* EggFilter.sys - KMDF upper filter for the Endgame Gear OP1 8K (USB 3367:1976).
 *
 * Binds as an UPPER FILTER on the HID collection device
 * (HID\VID_3367&PID_1976&MI_00), so it sits between hidclass.sys and the
 * HID transport. Every IOCTL_HID_READ_REPORT the class driver issues is
 * forwarded down, and the report bytes that come back are patched in place
 * before the request is completed upwards. hidclass then parses an ordinary
 * report, Raw Input delivers ordinary movement, and the game sees nothing
 * but physical mouse motion: no LLMHF_INJECTED, no extra HID device, no
 * SendInput, no hooks in the game process.
 */
#include <ntddk.h>
#include <wdf.h>
#include "ioctl.h"

#ifndef IOCTL_HID_READ_REPORT
#define IOCTL_HID_READ_REPORT  CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0001, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef IOCTL_HID_GET_COLLECTION_INFORMATION
#define IOCTL_HID_GET_COLLECTION_INFORMATION  CTL_CODE(FILE_DEVICE_KEYBOARD, 0x0004, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif

typedef struct _EGG_CONTEXT {
    EGG_STATE    state;
    KSPIN_LOCK   lock;
    ULONG64      last_shot;
    ULONG        shot_index;
    WDFDEVICE    device;
} EGG_CONTEXT, *PEGG_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(EGG_CONTEXT, EggGetContext)

static const GUID EggIfaceGuid = EGG_IFACE_GUID;

/* --------------------------------------------------------------- helpers */

static LONG EggAbsL(LONG v)
{
    return (v < 0) ? -v : v;
}

static SHORT EggClamp16(LONG v)
{
    if (v >  32767) return  32767;
    if (v < -32768) return -32768;
    return (SHORT)v;
}

/* Turn a float step into an integer count step, honouring min/max/rounding. */
static LONG EggStep(float v, float lo, float hi)
{
    LONG r;

    if (v >  hi) v =  hi;
    if (v < -hi) v = -hi;

    r = (v < 0.0f) ? -(LONG)(-v + 0.5f) : (LONG)(v + 0.5f);

    if (r > 0 && r < (LONG)lo) r =  (LONG)lo;
    if (r < 0 && r > -(LONG)lo) r = -(LONG)lo;

    return r;
}

/* Take one slice off the pending aim error.  Values arrive already converted
 * from screen pixels to mouse counts by the user-mode engine. */
static VOID EggConsumeAim(PEGG_CONTEXT ctx, LONG *ox, LONG *oy)
{
    float fx, fy;
    LONG  sx, sy;

    *ox = 0;
    *oy = 0;

    if (!ctx->state.aim_enabled) return;

    fx = ctx->state.aim_px_x;
    fy = ctx->state.aim_px_y;
    if (fx == 0.0f && fy == 0.0f) return;

    sx = EggStep(fx * ctx->state.aim_speed, ctx->state.aim_min_step, ctx->state.aim_max_step);
    sy = EggStep(fy * ctx->state.aim_speed, ctx->state.aim_min_step, ctx->state.aim_max_step);

    if (EggAbsL(sx) < (LONG)ctx->state.aim_deadzone_px) sx = 0;
    if (EggAbsL(sy) < (LONG)ctx->state.aim_deadzone_px) sy = 0;

    ctx->state.aim_px_x -= (float)sx;
    ctx->state.aim_px_y -= (float)sy;

    if (EggAbsL((LONG)ctx->state.aim_px_x) == 0) ctx->state.aim_px_x = 0.0f;
    if (EggAbsL((LONG)ctx->state.aim_px_y) == 0) ctx->state.aim_px_y = 0.0f;

    *ox = sx;
    *oy = sy;
}

/* Advance one recoil-table entry per rcs_interval_ms while LMB is held. */
static VOID EggRecoil(PEGG_CONTEXT ctx, UCHAR buttons, LONG *ox, LONG *oy)
{
    ULONG64 now, interval;

    *ox = 0;
    *oy = 0;

    if ((buttons & 0x01) == 0) {
        ctx->shot_index = 0;
        ctx->last_shot  = 0;
        return;
    }
    if (!ctx->state.rcs_enabled || ctx->state.rcs_shots == 0) return;

    now      = KeQueryInterruptTime();
    interval = (ULONG64)(ctx->state.rcs_interval_ms * 10000.0f);
    if (interval < 10000) interval = 10000;

    if (ctx->last_shot != 0 && (now - ctx->last_shot) < interval) return;

    ctx->last_shot = now;

    if (ctx->shot_index >= ctx->state.rcs_shots) {
        ctx->shot_index = 0;
        return;
    }

    *ox = (LONG)(ctx->state.rcs_table[ctx->shot_index].x * ctx->state.rcs_scale);
    *oy = (LONG)(ctx->state.rcs_table[ctx->shot_index].y * ctx->state.rcs_scale);
    ctx->shot_index++;
}

/* Patch one raw HID input report in place. */
static BOOLEAN EggPatchReport(PEGG_CONTEXT ctx, PUCHAR buf, SIZE_T len)
{
    LONG    ax = 0, ay = 0, rx = 0, ry = 0;
    LONG    x, y;
    SHORT   nx, ny;
    UCHAR   btn;
    KIRQL   old;
    BOOLEAN changed = FALSE;

    if (len < 5) return FALSE;
    if (ctx->state.x_off == 0 && ctx->state.y_off == 0) return FALSE;
    if ((SIZE_T)ctx->state.x_off + 2 > len) return FALSE;
    if ((SIZE_T)ctx->state.y_off + 2 > len) return FALSE;
    if ((SIZE_T)ctx->state.btn_off >= len) return FALSE;

    btn = buf[ctx->state.btn_off];

    KeAcquireSpinLock(&ctx->lock, &old);

    ctx->state.reports_seen++;

    EggConsumeAim(ctx, &ax, &ay);
    EggRecoil(ctx, btn, &rx, &ry);

    ax += rx;
    ay += ry;

    if (ctx->state.invert_x) ax = -ax;
    if (ctx->state.invert_y) ay = -ay;

    if (ax != 0 || ay != 0) {
        x = (LONG)(SHORT)(buf[ctx->state.x_off] | (buf[ctx->state.x_off + 1] << 8));
        y = (LONG)(SHORT)(buf[ctx->state.y_off] | (buf[ctx->state.y_off + 1] << 8));

        nx = EggClamp16(x + ax);
        ny = EggClamp16(y + ay);

        buf[ctx->state.x_off]     = (UCHAR)(nx & 0xFF);
        buf[ctx->state.x_off + 1] = (UCHAR)((nx >> 8) & 0xFF);
        buf[ctx->state.y_off]     = (UCHAR)(ny & 0xFF);
        buf[ctx->state.y_off + 1] = (UCHAR)((ny >> 8) & 0xFF);

        ctx->state.last_applied_x  = ax;
        ctx->state.last_applied_y  = ay;
        ctx->state.reports_modified++;
        changed = TRUE;
    }

    KeReleaseSpinLock(&ctx->lock, old);
    return changed;
}

/* ------------------------------------------------- request forwarding path */

static VOID EggForwardComplete(WDFREQUEST Request, WDFREQUEST Target,
                               WDFREQUESTCOMPLETION_PARAMS *Params, WDFCONTEXT Ctx)
{
    PEGG_CONTEXT ctx    = (PEGG_CONTEXT)Ctx;
    NTSTATUS     status = Params->IoStatus.Status;
    size_t       info   = (size_t)Params->IoStatus.Information;
    WDFMEMORY    mem;
    PVOID        buf;

    UNREFERENCED_PARAMETER(Target);

    if (NT_SUCCESS(status) && info >= 5 &&
        NT_SUCCESS(WdfRequestRetrieveOutputMemory(Request, &mem))) {
        buf = WdfMemoryGetBuffer(mem, NULL);
        if (buf) EggPatchReport(ctx, (PUCHAR)buf, info);
    }

    WdfRequestCompleteWithInformation(Request, status, info);
}

static VOID EggSendDown(PEGG_CONTEXT ctx, WDFDEVICE dev, WDFREQUEST Request)
{
    WdfRequestFormatRequestUsingCurrentType(Request);
    WdfRequestSetCompletionRoutine(Request, EggForwardComplete, ctx);

    if (!WdfRequestSend(Request, WdfDeviceWdmGetAttachedDevice(dev), WDF_NO_SEND_OPTIONS))
        WdfRequestComplete(Request, WdfRequestGetStatus(Request));
}

static VOID EggRead(WDFQUEUE Queue, WDFREQUEST Request, size_t Length)
{
    WDFDEVICE dev = WdfIoQueueGetDevice(Queue);

    UNREFERENCED_PARAMETER(Length);
    EggSendDown(EggGetContext(dev), dev, Request);
}

static VOID EggInternalDeviceControl(WDFQUEUE Queue, WDFREQUEST Request,
                                     size_t OutLen, size_t InLen, ULONG Code)
{
    WDFDEVICE dev = WdfIoQueueGetDevice(Queue);

    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);
    UNREFERENCED_PARAMETER(Code);

    EggSendDown(EggGetContext(dev), dev, Request);
}

/* --------------------------------------------------------- control device */

static VOID EggControlIo(WDFQUEUE Queue, WDFREQUEST Request, size_t OutLen,
                         size_t InLen, ULONG Code)
{
    PEGG_CONTEXT ctx    = EggGetContext(WdfIoQueueGetDevice(Queue));
    NTSTATUS     status = STATUS_INVALID_DEVICE_REQUEST;
    size_t       info   = 0;

    UNREFERENCED_PARAMETER(OutLen);
    UNREFERENCED_PARAMETER(InLen);

    if (Code == EGG_IOCTL_SET_STATE) {
        WDFMEMORY mem;
        PEGG_STATE in;
        size_t     sz;

        if (NT_SUCCESS(WdfRequestRetrieveInputMemory(Request, &mem))) {
            in = (PEGG_STATE)WdfMemoryGetBuffer(mem, &sz);
            if (in && sz >= sizeof(EGG_STATE) && in->magic == EGG_STATE_MAGIC) {
                KIRQL old;
                ULONG shots = in->rcs_shots;

                if (shots > EGG_MAX_SHOTS) shots = EGG_MAX_SHOTS;

                KeAcquireSpinLock(&ctx->lock, &old);

                ctx->state.aim_px_x        = in->aim_px_x;
                ctx->state.aim_px_y        = in->aim_px_y;
                ctx->state.aim_speed       = in->aim_speed;
                ctx->state.aim_min_step    = in->aim_min_step;
                ctx->state.aim_max_step    = in->aim_max_step;
                ctx->state.aim_deadzone_px = in->aim_deadzone_px;
                ctx->state.jitter          = in->jitter;
                ctx->state.aim_enabled     = in->aim_enabled ? 1u : 0u;
                ctx->state.rcs_enabled     = in->rcs_enabled ? 1u : 0u;
                ctx->state.rcs_scale       = in->rcs_scale;
                ctx->state.rcs_interval_ms = in->rcs_interval_ms;
                ctx->state.rcs_shots       = shots;
                RtlCopyMemory(ctx->state.rcs_table, in->rcs_table, sizeof(EGG_SHOT) * shots);
                ctx->state.report_id       = in->report_id;
                ctx->state.btn_off         = in->btn_off;
                ctx->state.x_off           = in->x_off;
                ctx->state.y_off           = in->y_off;
                ctx->state.invert_x        = in->invert_x;
                ctx->state.invert_y        = in->invert_y;
                ctx->state.seq             = in->seq;

                KeReleaseSpinLock(&ctx->lock, old);
                status = STATUS_SUCCESS;
            }
        }
    } else if (Code == EGG_IOCTL_GET_STATS) {
        WDFMEMORY mem;
        PEGG_STATE out;
        size_t     sz;

        if (NT_SUCCESS(WdfRequestRetrieveOutputMemory(Request, &mem))) {
            out = (PEGG_STATE)WdfMemoryGetBuffer(mem, &sz);
            if (out && sz >= sizeof(EGG_STATE)) {
                KIRQL old;

                KeAcquireSpinLock(&ctx->lock, &old);
                RtlCopyMemory(out, &ctx->state, sizeof(EGG_STATE));
                KeReleaseSpinLock(&ctx->lock, old);

                info   = sizeof(EGG_STATE);
                status = STATUS_SUCCESS;
            }
        }
    } else if (Code == EGG_IOCTL_PING) {
        status = STATUS_SUCCESS;
    }

    WdfRequestCompleteWithInformation(Request, status, info);
}

/* --------------------------------------------------------------- lifecycle */

static VOID EggStateDefaults(PEGG_CONTEXT ctx)
{
    RtlZeroMemory(&ctx->state, sizeof(ctx->state));
    ctx->state.magic           = EGG_STATE_MAGIC;
    ctx->state.aim_speed       = 0.020f;
    ctx->state.aim_min_step    = 1.0f;
    ctx->state.aim_max_step    = 450.0f;
    ctx->state.aim_deadzone_px = 3.0f;
    ctx->state.rcs_scale       = 0.90f;
    ctx->state.rcs_interval_ms = 100.0f;
    ctx->state.btn_off         = 0;
    ctx->state.x_off           = 1;
    ctx->state.y_off           = 3;
}

static NTSTATUS EggDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_IO_QUEUE_CONFIG   qcfg;
    WDFDEVICE             device;
    PEGG_CONTEXT          ctx;
    NTSTATUS              status;

    UNREFERENCED_PARAMETER(Driver);

    WdfFdoInitSetFilter(DeviceInit);
    WdfDeviceInitSetIoType(DeviceInit, WdfDeviceIoBuffered);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, EGG_CONTEXT);

    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) return status;

    ctx = EggGetContext(device);
    RtlZeroMemory(ctx, sizeof(*ctx));
    KeInitializeSpinLock(&ctx->lock);
    ctx->device = device;
    EggStateDefaults(ctx);

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoInternalDeviceControl = EggInternalDeviceControl;
    qcfg.EvtIoRead                  = EggRead;

    return WdfIoQueueCreate(device, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
}

static VOID EggControlCleanup(WDFOBJECT Object)
{
    UNREFERENCED_PARAMETER(Object);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG     config;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_IO_QUEUE_CONFIG   qcfg;
    PWDFDEVICE_INIT       init;
    WDFDEVICE             control;
    WDFDRIVER             driver;
    PEGG_CONTEXT          ctx;
    NTSTATUS              status;
    DECLARE_CONST_UNICODE_STRING(devName, EGG_DEVICE_NAME);
    DECLARE_CONST_UNICODE_STRING(symLink, EGG_WIN32_NAME);

    WDF_DRIVER_CONFIG_INIT(&config, EggDeviceAdd);

    status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                             &config, &driver);
    if (!NT_SUCCESS(status)) return status;

    init = WdfControlDeviceInitAllocate(driver, &SDDL_DEVOBJ_SYS_ALL_ADM_ALL);
    if (init == NULL) return STATUS_INSUFFICIENT_RESOURCES;

    WdfDeviceInitSetIoType(init, WdfDeviceIoBuffered);

    status = WdfDeviceInitAssignName(init, &devName);
    if (!NT_SUCCESS(status)) {
        WdfDeviceInitFree(init);
        return status;
    }

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, EGG_CONTEXT);
    attrs.EvtCleanupCallback = EggControlCleanup;

    status = WdfDeviceCreate(&init, &attrs, &control);
    if (!NT_SUCCESS(status)) {
        WdfDeviceInitFree(init);
        return status;
    }

    ctx = EggGetContext(control);
    RtlZeroMemory(ctx, sizeof(*ctx));
    KeInitializeSpinLock(&ctx->lock);
    ctx->device = control;
    EggStateDefaults(ctx);

    status = WdfDeviceCreateSymbolicLink(control, &symLink);
    if (!NT_SUCCESS(status)) return status;

    status = WdfDeviceCreateDeviceInterface(control, &EggIfaceGuid, NULL);
    if (!NT_SUCCESS(status)) return status;

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchSequential);
    qcfg.EvtIoDeviceControl = EggControlIo;

    status = WdfIoQueueCreate(control, &qcfg, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
    if (!NT_SUCCESS(status)) return status;

    WdfControlFinishInitializing(control);
    return STATUS_SUCCESS;
}
