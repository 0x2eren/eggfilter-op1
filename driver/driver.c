/* EggFilter.sys - HID upper filter for Endgame Gear OP1 8K Purple Frost.
Sits above hidclass on HID\VID_3367&PID_1976&MI_00. Every IRP_MJ_READ is forwarded
down, and the completed report's X/Y fields are rewritten before completion. */

#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include "ioctl.h"

#define EGG_POOL_TAG 'GggE'

typedef struct _EGG_SHOT_STATE { LARGE_INTEGER start; ULONG index; } EGG_SHOT_STATE;

typedef struct _EGG_GLOBAL {
    KSPIN_LOCK Lock;
    EGG_STATE State;
    ULONG AppliedSeq;
    float RemX, RemY;
    BOOLEAN AimActive;
    EGG_SHOT_STATE Shot;
    BOOLEAN TriggerWasDown;
} EGG_GLOBAL;

static EGG_GLOBAL g_Egg;
static WDFDEVICE g_ControlDevice = NULL;

static float EggClamp(float v, float lo, float hi) { if (v<lo) return lo; if (v>hi) return hi; return v; }

static ULONG EggRand(void) { static ULONG s=0x9E3779B9u; s^=s<<13; s^=s>>17; s^=s<<5; return s; }
static float EggJitter(float amp) { if (amp<=0.0f) return 0.0f; return ((float)(EggRand()&0xFFFF)/65535.0f*2.0f-1.0f)*amp; }

static VOID EggProcessReport(_Inout_updates_bytes_(len) PUCHAR buf, ULONG len)
{
    KIRQL irql; EGG_STATE *s=&g_Egg.State; LONG addX=0, addY=0;
    SHORT rawX, rawY; UCHAR buttons; BOOLEAN target;
    if (buf==NULL || len<8) return;
    InterlockedIncrement((LONG*)&s->reports_seen);
    KeAcquireSpinLock(&g_Egg.Lock, &irql);
    target = (s->magic==EGG_STATE_MAGIC);
    if (!target) { KeReleaseSpinLock(&g_Egg.Lock, irql); return; }
    if (s->seq != g_Egg.AppliedSeq) {
        g_Egg.AppliedSeq = s->seq;
        g_Egg.RemX = s->aim_px_x * s->counts_per_px_x;
        g_Egg.RemY = s->aim_px_y * s->counts_per_px_y;
        g_Egg.AimActive = (s->aim_enabled!=0) && (fabs(g_Egg.RemX)>0.01f || fabs(g_Egg.RemY)>0.01f);
    }
    if (g_Egg.AimActive) {
        float dist = sqrtf(g_Egg.RemX*g_Egg.RemX + g_Egg.RemY*g_Egg.RemY);
        float dz = s->aim_deadzone_px;
        if (dist<=dz || s->aim_enabled==0) { g_Egg.AimActive=FALSE; g_Egg.RemX=0; g_Egg.RemY=0; }
        else {
            float step = dist * EggClamp(s->aim_speed, 0.002f, 0.20f);
            if (step<s->aim_min_step) step=s->aim_min_step;
            if (step>s->aim_max_step) step=s->aim_max_step;
            if (step>dist) step=dist;
            addX += (LONG)(g_Egg.RemX/dist*step);
            addY += (LONG)(g_Egg.RemY/dist*step);
            g_Egg.RemX -= g_Egg.RemX/dist*step;
            g_Egg.RemY -= g_Egg.RemY/dist*step;
        }
    }
    buttons = buf[s->btn_off];
    {
        BOOLEAN down = (buttons&0x01)!=0;
        if (s->rcs_enabled && s->rcs_shots>0 && s->rcs_interval_ms>0.0f) {
            if (down) {
                LARGE_INTEGER now; float el;
                KeQuerySystemTimePrecise(&now);
                if (!g_Egg.TriggerWasDown) { g_Egg.Shot.start=now; g_Egg.Shot.index=0; }
                el = (float)((now.QuadPart-g_Egg.Shot.start.QuadPart)/10000.0);
                while (g_Egg.Shot.index<s->rcs_shots && el >= (float)g_Egg.Shot.index*s->rcs_interval_ms) {
                    addX += (LONG)(s->rcs_table[g_Egg.Shot.index].x*s->rcs_scale);
                    addY += (LONG)(s->rcs_table[g_Egg.Shot.index].y*s->rcs_scale);
                    g_Egg.Shot.index++;
                }
            }
            g_Egg.TriggerWasDown = down;
        } else { g_Egg.TriggerWasDown = down; }
    }
    if (addX==0 && addY==0) { KeReleaseSpinLock(&g_Egg.Lock, irql); return; }
    rawX = (SHORT)((short)(buf[s->x_off] | (buf[s->x_off+1]<<8)));
    rawY = (SHORT)((short)(buf[s->y_off] | (buf[s->y_off+1]<<8)));
    {
        LONG nx = rawX + addX; LONG ny = rawY + addY;
        if (nx>32767) nx=32767; if (nx<-32768) nx=-32768;
        if (ny>32767) ny=32767; if (ny<-32768) ny=-32768;
        buf[s->x_off]=(UCHAR)(nx&0xFF); buf[s->x_off+1]=(UCHAR)((nx>>8)&0xFF);
        buf[s->y_off]=(UCHAR)(ny&0xFF); buf[s->y_off+1]=(UCHAR)((ny>>8)&0xFF);
        s->last_applied_x=addX; s->last_applied_y=addY;
    }
    InterlockedIncrement((LONG*)&s->reports_modified);
    KeReleaseSpinLock(&g_Egg.Lock, irql);
}

static VOID EggReadComplete(WDFREQUEST Request, WDFIOTARGET Target, PWDF_REQUEST_COMPLETION_PARAMS Params, WDFCONTEXT Context)
{
    UNREFERENCED_PARAMETER(Target); UNREFERENCED_PARAMETER(Context);
    if (NT_SUCCESS(Params->IoStatus.Status) && Params->Parameters.Read.Buffer!=NULL && Params->Parameters.Read.Length>=8)
        EggProcessReport((PUCHAR)Params->Parameters.Read.Buffer, Params->Parameters.Read.Length);
    WdfRequestComplete(Request, Params->IoStatus.Status);
}

static VOID EggEvtIoRead(WDFQUEUE Queue, WDFREQUEST Request, size_t Length)
{
    WDFDEVICE Device = WdfIoQueueGetDevice(Queue); NTSTATUS status;
    UNREFERENCED_PARAMETER(Length);
    WdfRequestFormatRequestUsingCurrentType(Request);
    WdfRequestSetCompletionRoutine(Request, EggReadComplete, NULL);
    if (!WdfRequestSend(Request, WdfDeviceGetIoTarget(Device), WDF_NO_SEND_OPTIONS)) {
        status = WdfRequestGetStatus(Request);
        WdfRequestComplete(Request, NT_SUCCESS(status)?STATUS_UNSUCCESSFUL:status);
    }
}

static VOID EggEvtIoDefault(WDFQUEUE Queue, WDFREQUEST Request)
{
    WDFDEVICE Device = WdfIoQueueGetDevice(Queue); NTSTATUS status;
    WdfRequestFormatRequestUsingCurrentType(Request);
    if (!WdfRequestSend(Request, WdfDeviceGetIoTarget(Device), WDF_NO_SEND_OPTIONS)) {
        status = WdfRequestGetStatus(Request);
        WdfRequestComplete(Request, NT_SUCCESS(status)?STATUS_UNSUCCESSFUL:status);
    }
}

static VOID EggControlIo(WDFQUEUE Queue, WDFREQUEST Request)
{
    NTSTATUS status=STATUS_INVALID_DEVICE_REQUEST; size_t outLen=0, inLen=0;
    PVOID inBuf=NULL, outBuf=NULL; ULONG code=0; KIRQL irql;
    WDF_REQUEST_PARAMETERS p; WDF_REQUEST_PARAMETERS_INIT(&p);
    WdfRequestGetParameters(Request,&p);
    code = p.Parameters.DeviceIoControl.IoControlCode;
    switch(code) {
    case EGG_IOCTL_PING: WdfRequestComplete(Request,STATUS_SUCCESS); return;
    case EGG_IOCTL_SET_STATE:
        status = WdfRequestRetrieveInputBuffer(Request,sizeof(EGG_STATE),&inBuf,&inLen);
        if (!NT_SUCCESS(status)) break;
        KeAcquireSpinLock(&g_Egg.Lock,&irql);
        { uint32_t sn=g_Egg.State.reports_seen, md=g_Egg.State.reports_modified;
          int32_t lx=g_Egg.State.last_applied_x, ly=g_Egg.State.last_applied_y;
          RtlCopyMemory(&g_Egg.State, inBuf, sizeof(EGG_STATE));
          g_Egg.State.magic=EGG_STATE_MAGIC;
          g_Egg.State.reports_seen=sn; g_Egg.State.reports_modified=md;
          g_Egg.State.last_applied_x=lx; g_Egg.State.last_applied_y=ly; }
        KeReleaseSpinLock(&g_Egg.Lock,irql);
        status=STATUS_SUCCESS; break;
    case EGG_IOCTL_GET_STATS:
        status = WdfRequestRetrieveOutputBuffer(Request,sizeof(EGG_STATE),&outBuf,&outLen);
        if (!NT_SUCCESS(status)) break;
        KeAcquireSpinLock(&g_Egg.Lock,&irql);
        RtlCopyMemory(outBuf,&g_Egg.State,sizeof(EGG_STATE));
        KeReleaseSpinLock(&g_Egg.Lock,irql);
        WdfRequestCompleteWithInformation(Request,STATUS_SUCCESS,sizeof(EGG_STATE));
        return;
    default: break;
    }
    WdfRequestComplete(Request,status);
}

static BOOLEAN EggIsTargetDevice(WDFDEVICE Device)
{
    WDFMEMORY mem=NULL; NTSTATUS status; BOOLEAN match=FALSE;
    status = WdfDeviceAllocAndQueryProperty(Device, DevicePropertyHardwareID, NonPagedPoolNx, WDF_NO_OBJECT_ATTRIBUTES, &mem);
    if (NT_SUCCESS(status) && mem!=NULL) {
        PWCHAR ids=(PWCHAR)WdfMemoryGetBuffer(mem,NULL); PWCHAR p;
        for (p=ids; p && *p; p+=wcslen(p)+1) { if (wcsstr(p, L"VID_3367&PID_1976")!=NULL) { match=TRUE; break; } }
        WdfObjectDelete(mem);
    }
    return match;
}

static NTSTATUS EggCreateControlDevice(WDFDRIVER Driver)
{
    PWDFDEVICE_INIT init; WDFDEVICE dev; WDF_OBJECT_ATTRIBUTES attrs; WDF_IO_QUEUE_CONFIG qcfg; NTSTATUS status;
    init = WdfControlDeviceInitAllocate(Driver, &SDDL_DEVOBJ_SYS_ALL_ADM_RWX_WORLD_RWX_RES_RWX);
    if (!init) return STATUS_INSUFFICIENT_RESOURCES;
    { DECLARE_CONST_UNICODE_STRING(name, EGG_DEVICE_NAME); status=WdfDeviceInitAssignName(init,&name); if(!NT_SUCCESS(status)){WdfDeviceInitFree(init);return status;} }
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    status=WdfDeviceCreate(&init,&attrs,&dev); if(!NT_SUCCESS(status)) return status;
    status=WdfDeviceCreateDeviceInterface(dev,(LPCGUID)&EGG_IFACE_GUID_LOCAL,NULL); if(!NT_SUCCESS(status)) return status;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoDeviceControl=EggControlIo; qcfg.PowerManaged=WdfFalse;
    status=WdfIoQueueCreate(dev,&qcfg,WDF_NO_OBJECT_ATTRIBUTES,NULL); if(!NT_SUCCESS(status)) return status;
    WdfControlFinishInitializing(dev); g_ControlDevice=dev;
    return STATUS_SUCCESS;
}

static NTSTATUS EggEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    NTSTATUS status; WDFDEVICE device; WDF_IO_QUEUE_CONFIG qcfg; WDF_OBJECT_ATTRIBUTES attrs;
    UNREFERENCED_PARAMETER(Driver);
    WdfFdoInitSetFilter(DeviceInit);
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    status=WdfDeviceCreate(&DeviceInit,&attrs,&device); if(!NT_SUCCESS(status)) return status;
    if (!EggIsTargetDevice(device)) return STATUS_SUCCESS;
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&qcfg, WdfIoQueueDispatchParallel);
    qcfg.EvtIoRead=EggEvtIoRead; qcfg.EvtIoDefault=EggEvtIoDefault; qcfg.PowerManaged=WdfFalse;
    status=WdfIoQueueCreate(device,&qcfg,WDF_NO_OBJECT_ATTRIBUTES,NULL); if(!NT_SUCCESS(status)) return status;
    if (g_ControlDevice==NULL) { status=EggCreateControlDevice(WdfGetDriver()); if(!NT_SUCCESS(status)) return status; }
    DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "EggFilter: attached\n");
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG cfg; NTSTATUS status;
    UNREFERENCED_PARAMETER(RegistryPath);
    KeInitializeSpinLock(&g_Egg.Lock);
    g_Egg.State.magic=EGG_STATE_MAGIC; g_Egg.State.btn_off=0; g_Egg.State.x_off=1; g_Egg.State.y_off=3;
    g_Egg.State.aim_speed=0.020f; g_Egg.State.aim_min_step=1.0f; g_Egg.State.aim_max_step=450.0f;
    g_Egg.State.aim_deadzone_px=3.0f; g_Egg.State.jitter=0.35f;
    g_Egg.State.counts_per_px_x=0.055f; g_Egg.State.counts_per_px_y=0.055f;
    g_Egg.State.rcs_scale=0.90f; g_Egg.State.rcs_interval_ms=100.0f;
    WDF_DRIVER_CONFIG_INIT(&cfg, EggEvtDeviceAdd);
    cfg.DriverPoolTag=EGG_POOL_TAG;
    status=WdfDriverCreate(DriverObject,RegistryPath,WDF_NO_OBJECT_ATTRIBUTES,&cfg,WDF_NO_HANDLE);
    return status;
}
