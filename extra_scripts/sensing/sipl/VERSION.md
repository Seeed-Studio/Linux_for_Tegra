# SENSING SHW3G SIPL files for reComputer Thor J601

The libraries here are binaries. This file records which SENSING release they
come from and what Seeed changed, so they can be rebuilt or updated later.

## Vendor base

- SENSING package `TRD1_G2A_AGX_THOR_SIPL_JP7.2_L4TR39.2`, release **20261127**
  in its `Version.md` ("Added support for SHW3G * 4 camera modules
  (2064x1552@60fps)").
  Repository: https://github.com/SENSING-Technology/nvidia-jetson-camera-drivers
  Path: `Jetson AGX Thor Devkit/TRD1_G2A/JetPack7.2/TRD1_G2A_AGX_THOR_SIPL_JP7.2_L4TR39.2/`
- Driver source of that release, supplied by SENSING on 2026-12-03:
  `nvidia-jetson-sipl-linux-39.2-jetpack-7.2_shw3g.tar.gz`
  (md5 `9ad827230bf005410a90d1a662fb4c12`).

## Files

| File | Origin | md5 |
|---|---|---|
| `nito/SHW3G.nito` | SENSING 20261127, unmodified | `d2ebb253e6a977915c97e909e5cab0eb` |
| `nito/SHW3G_60FPS.nito` | SENSING 20261127, unmodified | `88d6c36b9005ccf8a954479d91b6e8d5` |
| `driver/libnvuddf_max96712_library.so` | built from the SENSING source with the Seeed changes below | `a10ef76cef4240db3cbc45e5c58591c7` |
| `driver/libnvuddf_shw3g_cameramodule_library.so` | built from the SENSING source with the Seeed changes below | `acae314ad7c3bb45fbc18759511ffcd5` |
| `query/j601/shw3g.json`, `shw3g-ext.json` | written by Seeed for the J601 carrier (free run / external trigger) | - |

## Seeed changes to the SENSING source

Kept as `shw3g-j601-sipl-src.patch` (md5 `94d35a82eb78bac2530984223f19ceba`,
14 files, +915/-48) by the Seeed BSP team; the patch and the SENSING source are
not part of this repository.

MAX96712 deserializer library:

1. 4x2 CSI mode: register 0x08A0 is written as 0x81 (SENSING: 0x01, which gives
   no frames on J601).
2. 4x2 CSI mode: the CSI lane rate follows `dphyRate` of the JSON (2.5 Gbps per
   lane) instead of a fixed 1.5 Gbps per lane.
3. External trigger for the J601 wiring: XHS comes from the SoC PWM10 on MFP2
   and is forwarded to the cameras; XVS comes from the MAX96712 frame-sync
   generator (30 or 60 Hz). SENSING's routing (XHS on MFP6, XVS on MFP2) does
   not exist on J601.
4. The library starts XVS and the XHS PWM (sysfs, `810c620000.pwm`) when
   streaming starts and stops the PWM when streaming stops, so external trigger
   needs no helper script.
5. Several SIPL transports can share one MAX96712, so each GMSL link gets its
   own transport and its own 2-lane CSI brick.
6. New deserializer power driver `SharedGpioDeserPower` (reference-counted PWDN
   GPIO for the shared deserializer), used by the platform JSONs.

SHW3G camera module library:

7. Reports the XVS / XHS rates of the selected mode to the deserializer driver
   (RAW12 30 fps: 30 Hz / 81 kHz; RAW10 60 fps: 60 Hz / 148.74 kHz). Sensor
   register tables are unchanged.

## Build

Changes 3 to 6 are compiled in only with `-DUDDF_SHW3G_J601_SYNC=ON`.

    cmake -DCMAKE_TOOLCHAIN_FILE=<aarch64 toolchain file> -DCMAKE_BUILD_TYPE=Release \
          -DUDDF_SHW3G_J601_SYNC=ON -DBUILD_HOLOLINK=OFF <patched source>
    make uddf_max96712_library uddf_shw3g_cameramodule_library

Toolchain: the BSP's `aarch64--glibc--stable-2022.08-1`. The shipped files are
the stripped build outputs.
