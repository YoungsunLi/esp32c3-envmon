import json
import socket
import subprocess
import time
import unittest
from contextlib import closing
from http.client import HTTPConnection, IncompleteRead
from pathlib import Path

WIFI = {"ssid": "envmon-test", "password": "emulator-only"}
# SHT4x 的 0xFD 测量命令把寄存器指针设到 0xFD，两个带 CRC 的字跨过 0xFF 回绕。
SHT4X = "0:0x46,reg=0xfd=0x66,reg=0xfe=0x66,reg=0xff=0x93,reg=0=0x80,reg=1=0,reg=2=0xa2"


class FirmwareTest(unittest.TestCase):
    def setUp(self):
        local = ("127.0.0.1", 0)
        with socket.create_server(local) as http, socket.create_server(local) as control:
            self.port = http.getsockname()[1]
            self.control = control.getsockname()
        # STA 子网不能与固件的配网热点 192.168.4.0/24 重叠。
        net = f"user,net=10.0.2.0/24,restrict=on,hostfwd=tcp:127.0.0.1:{self.port}-:80"
        self.emu = subprocess.Popen([
            "esp-emu", "--chip", "esp32c3", "--firmware", "build/factory.bin",
            "--elf", "build/esp32c3-envmon.elf", "--timeout", "60s", "--i2c-dev", SHT4X,
            "--control-tcp", f"127.0.0.1:{self.control[1]}",
            "--net", net, "--wifi-fw-ap-password", "", "--wifi-auth", "wpa2-psk",
            "--wifi-ssid", WIFI["ssid"], "--wifi-password", WIFI["password"],
        ], stdin=subprocess.DEVNULL)
        self.addCleanup(self.emu.wait)
        self.addCleanup(self.emu.kill)
        self.wait_status(partition="ota_0", ap=True, ssid=None, ip=None)

    def wait_status(self, **expected):
        deadline = time.monotonic() + 25
        while self.emu.poll() is None:
            try:
                status = self.api("status")
                if expected.items() <= status.items():
                    return
            except (ConnectionError, TimeoutError, IncompleteRead) as error:
                # 启动和关闭热点时，端口转发可能暂时没有可用链路。
                status = error
            if time.monotonic() >= deadline:
                self.fail(f"等待 {expected} 超时，最后一次响应：{status}")
            time.sleep(0.25)
        self.fail(f"模拟器提前退出：{self.emu.returncode}")

    def api(self, path, data=None):
        with closing(HTTPConnection("127.0.0.1", self.port, timeout=15 if path == "ota" else 2)) as conn:
            conn.request("GET" if data is None else "POST", f"/api/{path}", data)
            try:
                response = conn.getresponse()
            except (ConnectionError, TimeoutError) as error:
                if path != "ota":
                    raise
                # 重启可能截断响应，重发会覆盖原分区。
                print(f"OTA 响应中断：{error!r}，检查启动分区")
                return
            self.assertEqual(response.status, 200, response.reason)
            if data is None:
                return json.load(response)

    def upgrade_and_reset(self, **expected):
        # 两个分区运行同一镜像，只有分区名能区分确认与回滚。
        self.api("ota", Path("build/esp32c3-envmon.bin").read_bytes())
        self.wait_status(partition="ota_1", **expected)
        with socket.create_connection(self.control, timeout=5) as control:
            control.sendall(b"reset\n")
            with control.makefile("rb") as reply:
                self.assertEqual(reply.readline(), b"ok\n")

    def test_readings(self):
        self.assertEqual(self.api("readings"), {
            "temp_c": 25.0, "rh": 56.5, "temp_rh_sensor": "SHT4x",
            "co2_ppm": None, "co2_sensor": None,
        })

    def test_ota_rollback_without_ip(self):
        self.upgrade_and_reset(ap=True, ip=None)
        self.wait_status(partition="ota_0", ap=True)

    def test_provision_and_confirm_ota(self):
        self.api("wifi", json.dumps(WIFI))
        connected = {"ap": False, "ssid": WIFI["ssid"], "ip": "10.0.2.2"}
        self.wait_status(**connected)
        self.upgrade_and_reset(**connected)
        self.wait_status(partition="ota_1", **connected)


if __name__ == "__main__":
    unittest.main()
