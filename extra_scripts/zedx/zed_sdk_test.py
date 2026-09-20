#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
zed_sdk_test.py — ZED SDK 摄像头全链路测试 (ZED X / GMSL)

测试内容:
  0. 预检: 内核模块(bmi088/bmi_spsc), SPSC 设备, systemd 服务
     (自动修复已知的开机时序问题: bmi088 probe 失败被卸载)
  1. 打开相机 (ZED SDK / ZEDX_Daemon / 驱动全链路)
  2. 图像采集: 左/右目抓帧 + 帧率统计 + 图像亮度统计
  3. 深度输出: 有效点比例, 深度范围 (NEURAL 需要 TensorRT)
  4. IMU 数据: 加速度 (重力 ~9.8 m/s²) / 角速度
  5. 保存样张: /tmp/zed_test/ 下 left/right/depth 图

用法:
  python3 zed_sdk_test.py                     # 默认: NEURAL 深度, 60 帧
  python3 zed_sdk_test.py --depth performance # 兼容模式(无需 TensorRT)
  python3 zed_sdk_test.py --depth none        # 只测图像+IMU, 不跑深度
  python3 zed_sdk_test.py --frames 120
  python3 zed_sdk_test.py --no-fix            # 预检失败时不自动修复
  python3 zed_sdk_test.py --save /home/seeed  # 样张保存目录

退出码: 0=全部通过, 1=有失败项
"""
import argparse
import math
import os
import statistics
import subprocess
import sys
import time

import pyzed.sl as sl

PASS, FAIL = "\033[32m[通过]\033[0m", "\033[31m[失败]\033[0m"
INFO = "\033[1;34m"
END = "\033[0m"
results = []          # (项目, bool)


def is_one(serial: int) -> bool:
    """判断序列号是否为 ZED X One / One GS (单目) 家族"""
    try:
        # One GS 实测: 30xxxxxxx (10 位以下); 双目 ZED X: 40xxxxxxx
        return 30000000 <= serial < 40000000
    except Exception:
        return False


def discover_cameras():
    """枚举本地 GMSL 相机: 遍历 zed_info, 返回 [(serial, model_id, video, port)]"""
    import os, re
    cams = []
    base = "/sys/class/video4linux"
    for v in sorted(os.listdir(base)) if os.path.isdir(base) else []:
        zi = os.path.join(base, v, "zed_info")
        if not os.path.isdir(zi):
            continue
        try:
            g = lambda f: open(os.path.join(zi, f)).read().strip()
            cams.append({"video": v, "serial": int(g("serial")),
                         "model_id": int(g("model_id")),
                         "gmsl_port": int(g("gmsl_port")),
                         "name": g("name")})
        except Exception:
            pass
    return cams


def record(name, ok, detail=""):
    results.append((name, ok))
    print(f"  {PASS if ok else FAIL} {name}" + (f" — {detail}" if detail else ""))


def sh(cmd):
    """运行 shell 命令, 返回 stdout"""
    try:
        return subprocess.run(cmd, shell=True, capture_output=True,
                              text=True, timeout=30).stdout.strip()
    except Exception:
        return ""


# ---------------------------------------------------------------- 预检与自修复
def preflight(auto_fix=True):
    print(f"{INFO}== 0. 环境预检 =={END}")

    mod_ok = "bmi088" in sh("lsmod")
    spsc = sorted(os.listdir("/sys/class/bmi_spsc")) if os.path.isdir("/sys/class/bmi_spsc") else []
    svc = {s: sh(f"systemctl is-active {s}")
           for s in ("zed_x_daemon", "IMU_Daemon", "nvargus-daemon")}

    broken = (not mod_ok) or (not spsc) or any(v != "active" for v in svc.values())
    if broken and auto_fix:
        print("  预检发现问题, 尝试自动修复 (需要 sudo 密码)...")
        if not mod_ok or not spsc:
            print("   · 重新加载 bmi088 (修复开机时序问题)")
            sh("sudo modprobe bmi088")
            time.sleep(2)
            spsc = sorted(os.listdir("/sys/class/bmi_spsc")) if os.path.isdir("/sys/class/bmi_spsc") else []
        for s in ("IMU_Daemon", "zed_x_daemon"):
            if svc.get(s) != "active":
                print(f"   · 重启 {s}")
                sh(f"sudo systemctl restart {s}")
                time.sleep(3)
        svc = {s: sh(f"systemctl is-active {s}")
               for s in ("zed_x_daemon", "IMU_Daemon", "nvargus-daemon")}
        mod_ok = "bmi088" in sh("lsmod")

    record("内核模块 bmi088 / bmi_spsc 已加载", mod_ok)
    record("SPSC 设备节点 (/dev/spsc_bmi*)", bool(spsc),
           f"{' '.join(spsc) if spsc else '未找到'}")
    record("服务 zed_x_daemon / IMU_Daemon / nvargus-daemon",
           all(v == "active" for v in svc.values()),
           " ".join(f"{k.split('.')[0]}={v}" for k, v in svc.items()))
    return all(ok for _, ok in results)


# ---------------------------------------------------------------- 主测试
def main():
    ap = argparse.ArgumentParser(description="ZED SDK 摄像头全链路测试")
    ap.add_argument("--depth", choices=["neural", "performance", "none"],
                    default="neural", help="深度模式 (默认 neural)")
    ap.add_argument("--frames", type=int, default=60, help="抓帧数量 (默认 60)")
    ap.add_argument("--res", type=int, choices=[0, 1, 2], default=None,
                    help="分辨率: 0=HD2K 1=HD1200(默认) 2=HD720")
    ap.add_argument("--save", default="/tmp/zed_test", help="样张保存目录")
    ap.add_argument("--no-fix", action="store_true", help="预检失败时不自动修复")
    args = ap.parse_args()

    print(f"{INFO}== ZED SDK 摄像头全链路测试 (pyzed / SDK 5.4) =={END}")
    preflight(auto_fix=not args.no_fix)

    # 自动识别相机类型: One GS(单目) 用 CameraOne API, 双目用 Camera API
    cams = discover_cameras()
    mono_serials = [c["serial"] for c in cams if c["model_id"] >= 30]
    stereo_serials = [c["serial"] for c in cams if 0 < c["model_id"] < 30]
    print(f"    发现 {len(cams)} 个传感器: {len(stereo_serials)} 双目 + {len(mono_serials)} 单目(One GS)")
    for c in cams:
        print(f"    · {c['name']}  S/N {c['serial']}  model_id={c['model_id']}  ({c['video']})")

    depth_mode = {"neural": sl.DEPTH_MODE.NEURAL,
                  "performance": sl.DEPTH_MODE.PERFORMANCE,
                  "none": None}[args.depth]

    if mono_serials:
        # ---------------- One GS (CameraOne) ----------------
        print(f"\n{INFO}== 1b. 打开 ZED X One GS (CameraOne API) =={END}")
        for sn in mono_serials:
            cam1 = sl.CameraOne()
            init1 = sl.InitParametersOne()
            init1.set_from_serial_number(sn)
            status = cam1.open(init1)
            record(f"CameraOne.open(S/N {sn})", status == sl.ERROR_CODE.SUCCESS, str(status))
            if status == sl.ERROR_CODE.SUCCESS:
                info = cam1.get_camera_information()
                print(f"    型号: {info.camera_model}  S/N: {info.serial_number}")
                mat = sl.Mat()
                grabbed = 0
                for i in range(min(args.frames, 30)):
                    if cam1.grab() == sl.ERROR_CODE.SUCCESS:
                        grabbed += 1
                        if i == 0:
                            cam1.retrieve_image(mat, sl.VIEW.LEFT)
                record(f"One GS 抓帧 (S/N {sn})", grabbed > 0, f"{grabbed} 帧, {mat.get_width()}x{mat.get_height()}")
                sensors = sl.SensorsData()
                if cam1.get_sensors_data(sensors, sl.TIME_REFERENCE.CURRENT):
                    acc = sensors.get_imu_data().get_linear_acceleration()
                    g_norm = math.sqrt(sum(a * a for a in acc))
                    record(f"One GS IMU (S/N {sn})", 7.0 < g_norm < 12.0, f"|a|={g_norm:.2f} m/s²")
                cam1.close()

    if not stereo_serials:
        print("\n未发现双目相机, 跳过 stereo 测试")
        return summary()

    # ---------------- stereo (Camera) ----------------
    print(f"\n{INFO}== 1. 打开相机 (深度模式: {args.depth}) =={END}")
    cam = sl.Camera()
    init = sl.InitParameters()
    if depth_mode is not None:
        init.depth_mode = depth_mode
    if args.res is not None:
        init.camera_resolution = [sl.RESOLUTION.HD2K, sl.RESOLUTION.HD1200,
                                  sl.RESOLUTION.HD720][args.res]
    t0 = time.time()
    status = cam.open(init)
    open_ms = (time.time() - t0) * 1000
    record("cam.open()", status == sl.ERROR_CODE.SUCCESS,
           f"{status} ({open_ms:.0f} ms)")
    if status != sl.ERROR_CODE.SUCCESS:
        print("\n打开失败, 无法继续。先运行预检修复, 检查相机接线/上电。")
        summary()
        return 1

    info = cam.get_camera_information()
    cfg = info.camera_configuration
    print(f"    型号: {info.camera_model}  S/N: {info.serial_number}  "
          f"固件: {cfg.firmware_version}")
    print(f"    分辨率: {cfg.resolution}  帧率: {cfg.fps} fps")

    # ---- 2. 图像采集 ----
    print(f"\n{INFO}== 2. 图像采集 ({args.frames} 帧) =={END}")
    runtime = sl.RuntimeParameters()
    left, right, depth = sl.Mat(), sl.Mat(), sl.Mat()
    grabbed, t0 = 0, None
    for i in range(args.frames):
        if cam.grab(runtime) == sl.ERROR_CODE.SUCCESS:
            if t0 is None:
                t0 = time.time()
            grabbed += 1
            if i == args.frames - 1:            # 用最后一帧做统计/存样张
                cam.retrieve_image(left, sl.VIEW.LEFT)
                cam.retrieve_image(right, sl.VIEW.RIGHT)
                if depth_mode is not None:
                    cam.retrieve_measure(depth, sl.MEASURE.DEPTH)
    if grabbed > 1:
        fps = (grabbed - 1) / (time.time() - t0)
        record("抓帧", grabbed == args.frames,
               f"{grabbed}/{args.frames} 帧, {fps:.1f} fps")
    else:
        record("抓帧", False, f"仅 {grabbed} 帧")

    import numpy as np
    lv = left.get_data()
    bright = float(np.mean(lv))
    record("左目图像数据", lv.size > 0 and 0 < bright < 255,
           f"{left.get_width()}x{left.get_height()}, 平均亮度 {bright:.1f}")

    # ---- 3. 深度统计 ----
    if depth_mode is not None:
        print(f"\n{INFO}== 3. 深度输出 ({args.depth}) =={END}")
        dv = depth.get_data()
        valid = dv[np.isfinite(dv) & (dv > 0)]
        ratio = 100.0 * valid.size / dv.size
        record("深度有效点比例", ratio > 5.0, f"{ratio:.1f}%")
        if valid.size:
            record("深度数值范围", valid.size > 100,
                   f"min {valid.min():.0f} / 中值 {np.median(valid):.0f} / "
                   f"max {valid.max():.0f} mm (近处 min 小多为遮挡/近物)")

    # ---- 4. IMU ----
    print(f"\n{INFO}== 4. IMU 数据 =={END}")
    sensors = sl.SensorsData()
    if cam.get_sensors_data(sensors, sl.TIME_REFERENCE.CURRENT):
        acc = sensors.get_imu_data().get_linear_acceleration()
        gyr = sensors.get_imu_data().get_angular_velocity()
        g_norm = math.sqrt(sum(a * a for a in acc))
        record("IMU 加速度", 7.0 < g_norm < 12.0,
               f"({acc[0]:+.2f}, {acc[1]:+.2f}, {acc[2]:+.2f}) |a|={g_norm:.2f} m/s²")
        record("IMU 角速度", all(abs(g) < 5.0 for g in gyr),
               f"({gyr[0]:+.3f}, {gyr[1]:+.3f}, {gyr[2]:+.3f}) rad/s")
    else:
        record("IMU 数据读取", False, "get_sensors_data 失败")

    cam.close()

    # ---- 5. 保存样张 ----
    os.makedirs(args.save, exist_ok=True)
    for m, n in ((left, "left"), (right, "right"), (depth, "depth")):
        if m.get_width() > 0:
            try:
                m.write(os.path.join(args.save, f"{n}.png"))
            except Exception as e:
                print(f"    (保存 {n}.png 失败: {e})")
    print(f"\n{INFO}样张保存于: {args.save} (left/right/depth .png){END}")

    return summary()


def summary():
    n_ok = sum(1 for _, ok in results if ok)
    print(f"\n{INFO}== 结果: {n_ok}/{len(results)} 项通过 =={END}")
    for name, ok in results:
        if not ok:
            print(f"  {FAIL} {name}")
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
