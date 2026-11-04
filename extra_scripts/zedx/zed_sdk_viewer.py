#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
zed_sdk_viewer.py — ZED SDK 实时取流查看器 (ZED X / GMSL)

走 ZED SDK (sl.Camera) 采集, 支持三种显示方式:

  1. window  — OpenCV 窗口直接显示在 Jetson 所接显示器上 (DISPLAY=:0)
  2. web     — 本机起 MJPEG HTTP 服务, 任意电脑浏览器打开查看 (SSH 无屏也适用)
  3. stream  — ZED SDK 内建串流 (enable_streaming, 端口 30000),
               另一台机器可用 ZED 生态工具/SDK 以 STREAM 输入接收

用法:
  DISPLAY=:0 python3 zed_sdk_viewer.py                     # 本机显示器, 左目
  DISPLAY=:0 python3 zed_sdk_viewer.py --view depth        # 深度伪彩
  DISPLAY=:0 python3 zed_sdk_viewer.py --view side         # 左目+深度并排
  python3 zed_sdk_viewer.py --mode web                     # 浏览器 http://<IP>:8080
  python3 zed_sdk_viewer.py --mode stream                  # SDK 串流(端口30000)
  python3 zed_sdk_viewer.py --mode web --view side --fps 15

选项:
  --view   left | right | depth | side(默认)   显示内容 (side=左目+深度并排)
  --mode   window(默认) | web | stream         显示方式
  --port   web 端口 (默认 8080)
  --fps    目标帧率上限 (默认 30)
  --depth  neural(默认) | performance          深度模式
  按键 (window 模式): q/ESC 退出, s 截图到 /tmp/zed_snap_<n>.png
"""
import argparse
import math
import socket
import threading
import time

import cv2
import numpy as np
import pyzed.sl as sl

# 深度伪彩色化 (mm -> BGR)
def colorize_depth(dm, vmax=10000.0):
    valid = np.isfinite(dm)
    img = np.zeros((*dm.shape, 3), np.uint8)
    if valid.any():
        v = np.clip(np.nan_to_num(dm[valid], nan=vmax, posinf=vmax, neginf=0.0),
                    100.0, vmax)
        hue = (1.0 - (v - 100.0) / (vmax - 100.0)) * 120.0   # 近红远蓝
        hsv = np.stack([hue, np.full_like(hue, 220), np.full_like(hue, 255)], -1)
        bgr = cv2.cvtColor(hsv.astype(np.float32).reshape(1, -1, 3), cv2.COLOR_HSV2BGR)
        img[valid] = bgr.reshape(-1, 3).astype(np.uint8)
    return img


class ZedSource:
    """ZED SDK 采集线程: 持续 grab, 生成可显示帧 + FPS 统计"""

    def __init__(self, view, depth_mode, max_fps):
        self.view, self.max_fps = view, max_fps
        self.frame, self.fps, self.stop = None, 0.0, False
        self.lock = threading.Lock()
        self.n, self.t0 = 0, None

        self.cam = sl.Camera()
        init = sl.InitParameters()
        init.depth_mode = (sl.DEPTH_MODE.NEURAL if depth_mode == "neural"
                           else sl.DEPTH_MODE.PERFORMANCE)
        err = self.cam.open(init)
        if err != sl.ERROR_CODE.SUCCESS:
            raise RuntimeError(f"相机打开失败: {err} (先跑 zed_sdk_test.py 检查环境)")
        self.depth_mode = depth_mode

        self.mat = {"left": sl.Mat(), "right": sl.Mat(), "depth": sl.Mat()}
        threading.Thread(target=self._loop, daemon=True).start()

    def _loop(self):
        runtime = sl.RuntimeParameters()
        interval = 1.0 / self.max_fps
        last = 0.0
        while not self.stop:
            if self.cam.grab(runtime) == sl.ERROR_CODE.SUCCESS:
                now = time.time()
                if now - last < interval:
                    continue
                last = now
                self.n += 1
                if self.t0 is None:
                    self.t0 = now
                self.fps = (self.n - 1) / max(now - self.t0, 1e-6)

                # 取数 -> BGR 帧
                self.cam.retrieve_image(self.mat["left"], sl.VIEW.LEFT)
                left = self.mat["left"].get_data()[:, :, :3]  # RGBA->RGB
                if self.view in ("depth", "side"):
                    self.cam.retrieve_measure(self.mat["depth"], sl.MEASURE.DEPTH)
                    depth = self.colorize()
                    if self.view == "depth":
                        frame = depth
                    else:  # side: 并排
                        h = 720
                        lw = int(left.shape[1] * h / left.shape[0])
                        frame = np.hstack([cv2.resize(left, (lw, h)),
                                           cv2.resize(depth, (lw, h))])
                elif self.view == "right":
                    self.cam.retrieve_image(self.mat["right"], sl.VIEW.RIGHT)
                    frame = self.mat["right"].get_data()[:, :, :3]
                else:
                    frame = left

                # 叠加信息条
                info = (f"ZED X  {self.cam.get_camera_information().serial_number}  "
                        f"{self.view}  {self.fps:5.1f} fps  "
                        f"depth:{self.depth_mode}")
                cv2.rectangle(frame, (0, 0), (frame.shape[1], 30), (0, 0, 0), -1)
                cv2.putText(frame, info, (10, 22),
                            cv2.FONT_HERSHEY_SIMPLEX, 0.6, (255, 255, 255), 1)

                with self.lock:
                    self.frame = frame
        self.cam.close()

    def colorize(self):
        dm = self.mat["depth"].get_data()
        return colorize_depth(dm)

    def read(self):
        with self.lock:
            return None if self.frame is None else self.frame.copy()

    def close(self):
        self.stop = True
        time.sleep(0.5)


# ------------------------------------------------------------ web MJPEG 服务器
class MjpegServer:
    """极简 MJPEG HTTP 服务器: 浏览器直接打开 http://ip:port"""

    def __init__(self, src, port):
        self.src, self.port = src, port
        self.jpeg = None
        self.lock = threading.Lock()
        threading.Thread(target=self._encode, daemon=True).start()
        threading.Thread(target=self._serve, daemon=True).start()

    def _encode(self):
        while True:
            f = self.src.read()
            if f is not None:
                ok, buf = cv2.imencode(".jpg", f, [cv2.IMWRITE_JPEG_QUALITY, 80])
                if ok:
                    with self.lock:
                        self.jpeg = buf.tobytes()
            time.sleep(1.0 / 30)

    def _serve(self):
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("0.0.0.0", self.port))
        srv.listen(4)
        while True:
            conn, _ = srv.accept()
            threading.Thread(target=self._client, args=(conn,), daemon=True).start()

    def _client(self, conn):
        try:
            conn.recv(1024)
            conn.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: multipart/x-mixed-replace;"
                         b"boundary=frame\r\n\r\n")
            while True:
                with self.lock:
                    jpg = self.jpeg
                if jpg:
                    conn.sendall(b"--frame\r\nContent-Type: image/jpeg\r\n"
                                 b"Content-Length: " + str(len(jpg)).encode() +
                                 b"\r\n\r\n" + jpg + b"\r\n")
                time.sleep(1.0 / 30)
        except Exception:
            pass
        finally:
            try:
                conn.close()
            except Exception:
                pass


# ---------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description="ZED SDK 实时取流查看器")
    ap.add_argument("--view", choices=["left", "right", "depth", "side"],
                    default="side", help="显示内容 (默认 side=左目+深度并排)")
    ap.add_argument("--mode", choices=["window", "web", "stream"],
                    default="window", help="显示方式 (默认 window)")
    ap.add_argument("--port", type=int, default=8080, help="web 模式端口")
    ap.add_argument("--fps", type=int, default=30, help="帧率上限")
    ap.add_argument("--depth", choices=["neural", "performance"],
                    default="neural", help="深度模式")
    args = ap.parse_args()

    # web/stream 模式不需要深度也可以省, 保持简单: 一律开深度(除非 view=left/right)
    dm = args.depth if args.view in ("depth", "side") else "performance"

    # SDK 内建串流模式
    if args.mode == "stream":
        cam = sl.Camera()
        init = sl.InitParameters()
        init.depth_mode = (sl.DEPTH_MODE.NEURAL if args.depth == "neural"
                           else sl.DEPTH_MODE.PERFORMANCE)
        if cam.open(init) == sl.ERROR_CODE.SUCCESS:
            sp = sl.StreamingParameters()
            sp.port = 30000
            sp.codec = sl.STREAMING_CODEC.H264
            print("SDK 串流已开启: 端口 30000 (H264), Ctrl-C 退出")
            print("另一台机器: ZED SDK 以 InitParameters.input = "
                  "sl.InputType.set_from_stream(ip,30000) 打开")
            cam.enable_streaming(sp)
            try:
                while True:
                    if cam.grab(sl.RuntimeParameters()) != sl.ERROR_CODE.SUCCESS:
                        break
                    time.sleep(0.03)
            except KeyboardInterrupt:
                pass
            cam.close()
        return

    src = ZedSource(args.view, dm, args.fps)

    if args.mode == "web":
        MjpegServer(src, args.port)
        ip = socket.gethostbyname(socket.gethostname())
        print(f"浏览器打开: http://{ip}:{args.port}  (或 http://0.0.0.0:{args.port})")
        print("Ctrl-C 退出")
        try:
            while True:
                time.sleep(1)
        except KeyboardInterrupt:
            pass
    else:  # window
        win = "ZED SDK Viewer - %s (q退出, s截图)" % args.view
        cv2.namedWindow(win, cv2.WINDOW_NORMAL)
        snap = 0
        try:
            while True:
                f = src.read()
                if f is not None:
                    cv2.imshow(win, f)
                k = cv2.waitKey(1) & 0xFF
                if k in (ord("q"), 27):
                    break
                if k == ord("s"):
                    path = f"/tmp/zed_snap_{snap}.png"
                    cv2.imwrite(path, f)
                    print("截图:", path)
                    snap += 1
        finally:
            cv2.destroyAllWindows()
    src.close()
    print(f"结束 (平均 {src.fps:.1f} fps)")


if __name__ == "__main__":
    main()
