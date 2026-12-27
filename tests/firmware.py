import json
import socket
import subprocess
import time
import unittest
from contextlib import closing
from http.client import HTTPConnection, IncompleteRead

WIFI = {"ssid": "envmon-test", "password": "emulator-only"}
# SHT4x 的 0xFD 测量命令把寄存器指针设到 0xFD，两个带 CRC 的字跨过 0xFF 回绕。
SHT4X = "0:0x46,reg=0xfd=0x66,reg=0xfe=0x66,reg=0xff=0x93,reg=0=0x80,reg=1=0,reg=2=0xa2"


class FirmwareTest(unittest.TestCase):
    def setUp(self):
        with socket.create_server(("127.0.0.1", 0)) as listener:
            self.port = listener.getsockname()[1]
        # STA 子网不能与固件的配网热点 192.168.4.0/24 重叠。
        net = f"user,net=10.0.2.0/24,restrict=on,hostfwd=tcp:127.0.0.1:{self.port}-:80"
        self.emu = subprocess.Popen([
            "esp-emu", "--chip", "esp32c3", "--firmware", "build/factory.bin",
            "--elf", "build/esp32c3-envmon.elf", "--timeout", "40s", "--i2c-dev", SHT4X,
            "--net", net, "--wifi-fw-ap-password", "", "--wifi-auth", "wpa2-psk",
            "--wifi-ssid", WIFI["ssid"], "--wifi-password", WIFI["password"],
        ], stdin=subprocess.DEVNULL)
        self.addCleanup(self.emu.wait)
        self.addCleanup(self.emu.kill)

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
        with closing(HTTPConnection("127.0.0.1", self.port, timeout=5)) as conn:
            conn.request("GET" if data is None else "POST", f"/api/{path}", data)
            response = conn.getresponse()
            body = response.read()
            self.assertEqual(response.status, 200, body)
            return json.loads(body) if data is None else body

    def test_provision(self):
        self.wait_status(ap=True, ssid=None, ip=None)
        self.assertEqual(self.api("readings"), {
            "temp_c": 25.0, "rh": 56.5, "temp_rh_sensor": "SHT4x",
            "co2_ppm": None, "co2_sensor": None,
        })
        self.api("wifi", json.dumps(WIFI))
        self.wait_status(ap=False, ssid=WIFI["ssid"], ip="10.0.2.2")


if __name__ == "__main__":
    unittest.main()
