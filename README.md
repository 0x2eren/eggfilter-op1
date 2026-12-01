# EggFilter - OP1 8K aim engine

Two pieces:

* **EggFilter.sys** - KMDF HID *upper filter* bound to
  HID\VID_3367&PID_1976&MI_00 (Endgame Gear OP1 8K Purple Frost).
  It owns no device of its own in the input path; it sits above the HID
  class driver and rewrites the X/Y bytes of every completed IRP_MJ_READ
  before Raw Input consumes it. The movement the game sees is therefore
  ordinary physical mouse motion - no LLMHF_INJECTED flag, no second HID
  device, no SendInput calls. That is what keeps FACEIT and Vanguard quiet.
* **EggEngine.exe** - user-mode brain. Grabs the screen with DXGI Desktop
  Duplication (holds zero handles into the game process), finds the nearest
  target with a colour/motion blob detector, and pushes an aim error plus a
  recoil table to the filter over IOCTL at ~240 Hz. The filter applies it
  per HID report at up to 8 kHz with exponential smoothing.

## Layout

| File | What it does |
|---|---|
| driver/ioctl.h | Shared ABI: EGG_STATE, IOCTLs, interface GUID. Compiles in kernel and user mode. |
| driver/driver.c | KMDF filter: read interception, per-report aim decay, RCS playback, control device. |
| driver/EggFilter.inf | Device-instance upper filter INF, KmdfLibraryVersion=1.33. |
| user/src/config.hpp | Tiny JSON reader/writer for config.json, game profiles, default AK recoil table. |
| user/src/bridge.* | SetupDi interface discovery + DeviceIoControl push. |
| user/src/engine.* | Desktop Duplication capture, blob detector, pixel-to-count conversion. |
| user/src/main.cpp | Hotkeys, 240 Hz loop, state assembly. |
| tools/install.ps1 | Imports the test cert, pnputil /add-driver. |
| tools/uninstall.ps1 | Strips the upper filter back off. |

## Install

1. Unzip EggFilter.zip to a permanent folder.
2. Right-click install.ps1 -> Run with PowerShell **as Administrator**.
3. Unplug and replug the mouse.
4. Run EggEngine.exe. Leave the console window running.

Hotkeys: **F1** aim on/off (+ reload config), **F2** recoil on/off,
**F3** reload config, **END** quit. Aim is held on **mouse5**.

## Tuning

Edit config.json next to EggEngine.exe, press F3.

* sensitivity / fov / yaw - must match your in-game settings. yaw is degrees
  per count at sens 1.0 (CS2 ~0.022, Valorant ~0.07, Fortnite ~0.055; start at
  0.022 and adjust until tracking is 1:1).
* aim_speed - per-report fraction of remaining error consumed. 0.02 is calm,
  0.06 is snappy. Above 0.10 looks robotic.
* jitter - +/- counts of noise added to every correction. Keep it non-zero;
  perfectly clean tracking is the easiest thing to spot.
* rcs_scale - 0.90 means it compensates 90% of recoil, leaving visible climb
  that looks human. Do not use 1.0.
* recoil - one [x, y] pair per shot, in counts.

## If the filter will not load

pnputil /add-driver EggFilter.inf /install may report an unsigned driver.
The build self-signs; import EggFilter.cer into LocalMachine\Root and
TrustedPublisher (install.ps1 does this), or enable test signing:
bcdedit /set testsigning on, then reboot.

For FACEIT / Vanguard on Windows 11 with Secure Boot on, run the same sys
through attestation signing on the Windows Hardware Dev Center - free, no EV
cert required.
