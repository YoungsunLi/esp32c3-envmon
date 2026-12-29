import json
import os
import socket
import subprocess
import sys
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack, closing, contextmanager
from http.client import HTTPConnection, IncompleteRead
from pathlib import Path
from queue import Queue

sys.path.append(str(Path(__file__).parent / "esp-emulator/tools"))
from cosim_tcp import Device, Session, gpio_claim, i2c_claim, pulse_drive, spi_claim
from cosim_tcp.devices.lcd_view import MAX_SIDE, Panel
from cosim_tcp.picture import png

WIFI = {"ssid": "envmon-test", "password": "emulator-only"}
DAY = 86400
MIDNIGHT = 20_000 * DAY

# Sensirion 帧预置每个字的 CRC，避免和驱动共用换算或校验逻辑。
SHT4X = {"fd": "666693 8000a2"}
SCD30_FRC_420 = "520401a44d"
SCD4X = {"3f86": "", "3646": "", "2313": "0001b0", "2322": "000081", "21b1": "",
         "e4b8": "0001b0", "ec05": "03202a 5f161a 8000a2"}
CO2 = {
    "SCD30": {0x61: {"0010000081": "", "0202": "0001b0", SCD30_FRC_420: "",
                     "0300": "44480f 000081 41a000 000081 424855 000081"}},
    "SCD40": {0x62: {**SCD4X, "202f": "000081"}},
    "SCD41": {0x62: {**SCD4X, "202f": "1000ef"}},
}
TEMP_RH = {
    "SHT4x": ({0x44: SHT4X}, 25.0, 56.5),
    "SHT3x": ({0x44: {"2c06": "666693 666693"}}, 25.0, 40.0),
    "HDC1080": ({0x40: {"ff": "1050", "fe": "5449", "021000": "", "00": "6000a000"}}, 21.88, 62.5),
}


class SensorBus(Device):
    def __init__(self):
        super().__init__(None)
        self.devices = {}
        self.pending = {}
        self.writes = set()

    def claims(self):
        return [i2c_claim(addr, scl_pin=3, sda_pin=4) for addr in (0x40, 0x44, 0x46, 0x61, 0x62)]

    def i2c(self, t):
        commands = self.devices.get(t.addr)
        if commands is None:
            return False, b""
        if t.write:
            command = t.write.hex()
            self.writes.add(command)
            reply = commands.get(command)
            if reply is None:
                return False, b""
            # Sensirion 命令写入和读回应答是两次独立事务。
            self.pending[t.addr] = bytes.fromhex(reply)
        if not t.read_len:
            return True, b""
        data = self.pending.pop(t.addr)
        return len(data) == t.read_len, data


class Screen(Device):
    BUTTON = 9

    def __init__(self):
        super().__init__(None)
        self.panel = Panel(dc_pin=5)
        self.frames = Queue()
        self.capture_at = None
        self.resets = 0

    def reset(self):
        self.resets += 1
        self.madctl = None
        self.panel.reset()

    def claims(self):
        return [spi_claim(10), gpio_claim(1 << self.BUTTON)]

    def spi(self, transfer):
        self.panel.transfer(transfer)
        # 模拟器忽略 MADCTL，单独核对 SPI 上的行列方向位。
        if self.panel.cmd == 0x36 and self.panel.args:
            self.madctl = self.panel.args[0]

    def tick(self, now):
        if self.capture_at is not None and now >= self.capture_at:
            self.capture_at = None
            self.frames.put(bytes(self.panel.fb))

    def press(self):
        self.bus.send(pulse_drive(self.bus.now + 10_000_000, self.BUTTON, False, [150_000_000]))

    def capture(self, height=280, offset=20):
        # 按模拟时间等过一次 1 秒的界面刷新，避免宿主机负载改变按键和截图的先后关系。
        self.capture_at = self.bus.now + 1_500_000_000
        frame = self.frames.get(timeout=8)
        # IPS 面板的极性与模拟器相反。
        rgb = frame.translate(bytes(reversed(range(256))))
        return [rgb[y * MAX_SIDE * 3:(y * MAX_SIDE + 240) * 3] for y in range(offset, offset + height)]


class FirmwareTest(unittest.TestCase):
    def setUp(self):
        with ExitStack() as stack:
            sockets = [stack.enter_context(socket.create_server(("127.0.0.1", 0))) for _ in range(3)]
            self.port, self.control_port, self.bus_port = (s.getsockname()[1] for s in sockets)
        # STA 子网不能与固件的配网热点 192.168.4.0/24 重叠。
        net = f"user,net=10.0.2.0/24,restrict=on,hostfwd=tcp:127.0.0.1:{self.port}-:80"
        self.emu = subprocess.Popen([
            "esp-emu", "--chip", "esp32c3", "--firmware", "build/factory.bin",
            "--elf", "build/esp32c3-envmon.elf", "--timeout", "120s",
            "--control-tcp", f"127.0.0.1:{self.control_port}", "--cosim-tcp", f"127.0.0.1:{self.bus_port}",
            "--net", net, "--wifi-fw-ap-password", "", "--wifi-auth", "wpa2-psk",
            "--wifi-ssid", WIFI["ssid"], "--wifi-password", WIFI["password"],
        ], stdin=subprocess.DEVNULL)
        self.addCleanup(self.emu.wait)
        self.addCleanup(self.emu.kill)
        self.wait_for("status", partition="ota_0", ap=True, ssid=None, ip=None)

    def wait_for(self, path, **expected):
        deadline = time.monotonic() + 25
        while self.emu.poll() is None:
            try:
                result = self.api(path)
                if expected.items() <= result.items():
                    return
            except (ConnectionError, TimeoutError, IncompleteRead) as error:
                # 启动和关闭热点时，端口转发可能暂时没有可用链路。
                result = error
            if time.monotonic() >= deadline:
                self.fail(f"等待 {expected} 超时，最后一次响应：{result}")
            time.sleep(0.25)
        self.fail(f"模拟器提前退出：{self.emu.returncode}")

    def connection(self, *, ota=False):
        return closing(HTTPConnection("127.0.0.1", self.port, timeout=15 if ota else 2))

    def api(self, path, data=None, *, status=200):
        ota = path == "ota"
        with self.connection(ota=ota) as conn:
            conn.request("GET" if data is None else "POST", f"/api/{path}", data)
            try:
                response = conn.getresponse()
            except (ConnectionError, TimeoutError) as error:
                if not ota:
                    raise
                # 重启可能截断响应，重发会覆盖原分区。
                print(f"OTA 响应中断：{error!r}，检查启动分区")
                return
            self.assertEqual(response.status, status, response.reason)
            if data is None:
                return json.load(response)

    def upgrade_and_reset(self, **expected):
        # 两个分区运行同一镜像，只有分区名能区分确认与回滚。
        self.api("ota", Path("build/esp32c3-envmon.bin").read_bytes())
        self.wait_for("status", partition="ota_1", **expected)
        self.reset()

    def reset(self):
        with socket.create_connection(("127.0.0.1", self.control_port), timeout=5) as control:
            control.sendall(b"reset\n")
            with control.makefile("rb") as reply:
                self.assertEqual(reply.readline(), b"ok\n")

    def check_readings(self, bus, co2=None, temp_rh=None):
        devices = CO2[co2] if co2 else {}
        temp, rh = (20.0, 50.0) if co2 else (None, None)
        if temp_rh:
            sensor, temp, rh = TEMP_RH[temp_rh]
            devices = devices | sensor
        bus.devices = devices
        self.wait_for("readings", temp_c=temp, rh=rh, temp_rh_sensor=temp_rh or co2,
                      co2_ppm=800 if co2 else None, co2_sensor=co2)

    @contextmanager
    def sensor_bus(self, *parts):
        bus = SensorBus()
        devices = [bus, *parts]
        session = Session(self.bus_port, devices)
        with closing(session.sock), ThreadPoolExecutor(1) as worker:
            task = worker.submit(session.run)
            try:
                yield bus
            finally:
                for device in devices:
                    device.finish()
                self.assertEqual(task.result(), [])

    def reset_display(self, screen, height=280, offset=20):
        self.reset()
        self.wait_for("status", ap=True)
        return screen.capture(height, offset)

    @contextmanager
    def display(self, sensors):
        screen = Screen()
        with self.sensor_bus(screen) as bus:
            bus.devices = sensors
            # 总线在启动后才接入，复位才能捕获屏幕初始化和首帧。
            yield screen, self.reset_display(screen)

    def check_page(self, name, image, gap, card):
        # 未选尺寸的方屏看不到默认底栏，热点名和 IP 都要落在顶部可见区。
        black = bytes(240 * 3)
        self.assertEqual(image[gap], black)
        self.assertNotEqual(image[card], black)
        height = len(image)
        if height == 240:
            self.assertNotEqual(image[-10], black)
        else:
            self.assertNotEqual(image[17], black)
            self.assertNotEqual(image[33], black)
        self.assertEqual(image[-1], black)
        if output := os.environ.get("ENVMON_SCREENSHOTS"):
            suffix = "" if height == 280 else f"-{height}"
            with (Path(output) / f"{name}{suffix}.png").open("xb") as file:
                file.write(png(240, height, image))

    def test_display(self):
        with self.display(CO2["SCD30"] | TEMP_RH["SHT4x"][0]) as (screen, home):
            self.assertEqual((screen.panel.width, screen.panel.height), (240, 300))
            for height, offset, home_gap, system_gap in ((280, 20, 156, 128), (240, 0, 118, 90), (320, 0, 180, 152)):
                with self.subTest(height=height):
                    if height != 280:
                        self.api("settings", json.dumps({"height": height}))
                        home = screen.capture(height, offset)
                    self.assertEqual(self.api("settings")["screen"]["height"], height)
                    self.check_page("home", home, home_gap, system_gap)
                    screen.press()
                    self.check_page("system", screen.capture(height, offset), system_gap, home_gap)
                    screen.press()
                    self.assertEqual(screen.capture(height, offset), home)
            self.assertEqual(screen.resets, 1)

    def test_display_square_flip(self):
        with self.display({}) as (screen, home):
            for invalid in (260, 240.5, "320", None):
                self.api("settings", json.dumps({"height": invalid}), status=400)
            self.api("settings", '{"height":240}')
            square = screen.capture(240, 0)
            self.assertEqual(screen.madctl & 0xe0, 0)
            self.api("settings", '{"flip":true}')
            self.assertEqual(screen.capture(240, 80), square)
            self.assertEqual(screen.madctl & 0xe0, 0xc0)
            self.assertEqual(self.reset_display(screen, 240, 80), square)
            self.assertEqual(screen.madctl & 0xe0, 0xc0)
            self.assertEqual(self.api("settings")["screen"]["height"], 240)
            self.api("settings", '{"height":280}')
            self.assertEqual(screen.capture(), home)
            self.assertEqual(screen.madctl & 0xe0, 0xc0)

    def test_display_color_order(self):
        with self.display({}) as (screen, _):
            # 模拟器不交换颜色，检查 MADCTL 的 BGR 位和旋转位。
            self.assertFalse(self.api("settings")["screen"]["bgr"])
            self.assertEqual(screen.madctl & 0x08, 0)
            self.api("settings", '{"bgr":1}', status=400)
            self.api("settings", '{"bgr":true,"flip":true}')
            screen.capture()
            self.assertEqual(screen.madctl & 0xc8, 0xc0)
            self.reset_display(screen)
            self.assertTrue(self.api("settings")["screen"]["bgr"])
            self.assertEqual(screen.madctl & 0xc8, 0xc8)
            self.api("settings", '{"height":240,"flip":false,"bgr":false}')
            screen.capture(240, 0)
            self.assertEqual(screen.madctl & 0xc8, 0x08)
            self.reset_display(screen, 240, 0)
            self.assertEqual(screen.madctl & 0xc8, 0)

    def test_display_language(self):
        with self.display({}) as (screen, home):
            self.assertEqual(self.api("settings")["screen"]["language"], "zh")
            self.api("settings", '{"language":"en"}')
            english = screen.capture()
            self.assertNotEqual(english, home)
            self.assertEqual(self.reset_display(screen), english)
            self.assertEqual(self.api("settings")["screen"]["language"], "en")
            self.api("settings", '{"language":"zh"}')
            self.assertEqual(screen.capture(), home)

    def test_sensor_matrix(self):
        with self.sensor_bus() as bus:
            for co2 in (None, *CO2):
                # SCD40 和 SCD41 共用地址，换模块前要让固件采到一次断开。
                self.check_readings(bus)
                if co2:
                    self.check_readings(bus, co2)
                for sensor in TEMP_RH:
                    self.check_readings(bus, co2, sensor)

    def test_bad_crc_keeps_co2_only(self):
        with self.sensor_bus() as bus:
            good = CO2["SCD30"] | {0x46: SHT4X}
            bus.devices = good
            self.wait_for("readings", temp_rh_sensor="SHT4x", co2_sensor="SCD30")
            bus.devices = good | {0x46: {"fd": "666693 8000a3"}}
            self.wait_for("readings", temp_c=None, rh=None, temp_rh_sensor=None, co2_ppm=800)
            bus.devices = good
            _, temp, rh = TEMP_RH["SHT4x"]
            self.wait_for("readings", temp_c=temp, rh=rh, temp_rh_sensor="SHT4x", co2_ppm=800)

    def test_forced_calibration_before_warmup(self):
        with self.sensor_bus() as bus:
            for co2 in CO2:
                self.check_readings(bus, co2)
                body = json.dumps({"co2_sensor": co2, "ppm": 420})
                self.api("co2/frc", body, status=200 if co2 == "SCD30" else 409)
                self.check_readings(bus)
            self.assertIn(SCD30_FRC_420, bus.writes)

    def record_before_midnight(self, bus):
        # 历史文件按 UTC 日切分；在分钟结束前校时，保留几秒供采样任务累加。
        self.check_readings(bus, "SCD30")
        self.api("time", str(MIDNIGHT - 4))
        self.wait_for("status", history_days=1)

    def test_timezone(self):
        zones = self.api("timezones")
        self.assertEqual(self.api("settings")["timezone"], "UTC+08:00")
        for zone in ("UTC+05:45", "America/New_York"):
            self.assertIn(zone, zones)
        self.api("settings", '{"timezone":"UTC+05:45"}')
        self.reset()
        self.wait_for("status", timezone="UTC+05:45", utc_offset_min=345)
        for invalid in ("UTC+15:00", "UTC\0:15", None):
            self.api("settings", json.dumps({"timezone": invalid, "season": "summer"}), status=400)
        self.api("settings", r'{"timezone":"UTC\u00xx","season":"summer"}', status=400)
        settings = self.api("settings")
        self.assertEqual((settings["timezone"], settings["season"]), ("UTC+05:45", "auto"))

        # 以 IANA 切换时刻为准，避免与固件共用周日换算逻辑。
        for zone, transition, before, after in (
            ("America/New_York", 1772953200, -300, -240),
            ("America/New_York", 1793512800, -240, -300),
            ("Europe/Berlin", 1792890000, 120, 60),
            ("Australia/Adelaide", 1791045000, 570, 630),
            ("Pacific/Auckland", 1790431200, 720, 780),
        ):
            self.api("settings", json.dumps({"timezone": zone}))
            for timestamp, minutes in ((transition - 300, before), (transition, after)):
                self.api("time", str(timestamp))
                status = self.api("status")
                self.assertEqual(status["utc_offset_min"], minutes, zone)
                self.assertLess(abs(status["time"] - timestamp), 10)

    def test_history_across_midnight_and_reset(self):
        with self.sensor_bus() as bus:
            self.record_before_midnight(bus)
            self.reset()
            self.wait_for("status", history_days=1, time_source=None)
            self.check_readings(bus, temp_rh="SHT3x")
            self.api("time", str(MIDNIGHT + 56))
            self.wait_for("status", history_days=2)

        hour = self.api("history?range=1h")
        self.api("settings", '{"timezone":"UTC-05:00"}')
        self.assertEqual(self.api("history?range=1h"), hour)
        day = self.api("history?range=1d")
        self.assertEqual(hour["temp"][-3:], [20, 25, None])
        self.assertEqual(hour["co2"][-3:], [800, None, None])
        self.assertEqual(day["temp"][-1], 22.5)
        self.assertEqual(day["rh"][-1], 45)
        self.assertEqual(day["co2"][-1], 800)

    def test_oldest_day_evicted(self):
        with self.sensor_bus() as bus:
            self.record_before_midnight(bus)
            self.assertEqual(self.api("history?range=1h")["co2"][-2], 800)
            for offset in range(1, 50):
                self.api("time", str(MIDNIGHT + offset * DAY))
                self.wait_for("status", history_days=offset + 1)

            # 天数达到上限后不再增长，须靠新样本确认第 51 天已入库。
            self.api("time", str(MIDNIGHT + 49 * DAY + 56))
            self.wait_for("history?range=1h", co2=[None] * 58 + [800, None])
            self.api("time", str(MIDNIGHT))
            # 新文件可读时清理可能还在进行，复位又会单独触发清理。
            self.wait_for("history?range=1h", t0=MIDNIGHT - 59 * 60, co2=[None] * 60)
            self.assertEqual(self.api("status")["history_days"], 50)

    def test_webui_with_idle_connections(self):
        # 旧浏览器可保留六条空闲连接，新页面还要另开连接下载字体。
        with ExitStack() as stack:
            for path in ["/api/readings"] * 6 + ["/", "/num.woff2"]:
                conn = stack.enter_context(self.connection())
                conn.request("GET", path)
                with conn.getresponse() as response:
                    self.assertEqual(response.status, 200, path)
                    self.assertTrue(response.read(), path)

    def test_ota_rollback_without_ip(self):
        self.upgrade_and_reset(ap=True, ip=None)
        self.wait_for("status", partition="ota_0", ap=True)

    def test_provision_and_confirm_ota(self):
        self.api("wifi", json.dumps(WIFI))
        connected = {"ap": False, "ssid": WIFI["ssid"], "ip": "10.0.2.2"}
        self.wait_for("status", **connected)
        self.upgrade_and_reset(**connected)
        self.wait_for("status", partition="ota_1", **connected)


if __name__ == "__main__":
    unittest.main()
