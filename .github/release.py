import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from string import Template

BUILD = Path("build")
RELEASE = BUILD / "release"
PAGES = BUILD / "pages"


def write_licenses():
    idf = Path(os.environ["IDF_PATH"])
    components = idf / "components"
    nimble = components / "bt/host/nimble/nimble"
    lwip = components / "lwip/lwip"
    managed = Path("managed_components")
    lvgl = managed / "lvgl__lvgl"
    fonts = lvgl / "scripts/built_in_font/font_license"
    notices = {
        "esp32c3-envmon": Path("LICENSE"),
        "Barlow Semi Condensed": Path("components/webui/www/OFL-Barlow.txt"),
        "Noto Sans SC": Path("components/display/fonts/OFL-NotoSansSC.txt"),
        "LVGL": lvgl / "LICENCE.txt",
        "Montserrat": fonts / "Montserrat/OFL.txt",
        "Font Awesome 5": fonts / "FontAwesome5/LICENSE.txt",
        "cJSON": managed / "espressif__cjson/LICENSE",
        "esp_littlefs": managed / "joltwallet__littlefs/LICENSE",
        "littlefs": managed / "joltwallet__littlefs/src/littlefs/LICENSE.md",
        "ESP-IDF, esp_lvgl_port, mDNS (Espressif Systems)": idf / "LICENSE",
        "FreeRTOS": components / "freertos/FreeRTOS-Kernel/tasks.c",
        "TLSF": lvgl / "src/stdlib/builtin/lv_tlsf.h",
        "Picolibc": components / "esp_libc/COPYING.picolibc",
        "HTTP Parser": components / "http_parser/LICENSE.txt",
        "wpa_supplicant": components / "wpa_supplicant/README",
        "Mbed TLS": components / "mbedtls/mbedtls/LICENSE",
        "TF-PSA-Crypto": components / "mbedtls/mbedtls/tf-psa-crypto/LICENSE",
        "Apache Mynewt NimBLE": nimble / "LICENSE",
        "NimBLE NOTICE": nimble / "NOTICE",
        "NimBLE queue": nimble / "porting/nimble/include/os/queue.h",
        "NimBLE mbuf": nimble / "porting/nimble/src/os_mbuf.c",
        "TinyCrypt": nimble / "ext/tinycrypt/LICENSE",
        "lwIP": lwip / "COPYING",
    }
    for module in ("core/tcp", "core/dns", "core/ipv4/dhcp", "core/ipv4/etharp", "core/ipv4/igmp",
                   "core/ipv4/acd", "core/ipv6/ip6", "core/ipv6/dhcp6", "apps/sntp/sntp"):
        notices[f"lwIP {module}"] = lwip / f"src/{module}.c"

    with (RELEASE / "LICENSES.txt").open("w", encoding="utf-8") as output:
        for name, source in notices.items():
            text = source.read_text(encoding="utf-8")
            # 部分组件只在源码头部保留了完整的版权与许可声明。
            if source.suffix in {".c", ".h"}:
                text = next(block for block in re.findall(r"/\*.*?\*/", text, re.S)
                            if "Redistribution and use" in block or "Permission is hereby granted" in block)
            print(f"=== {name} ===\n\n{text.strip()}\n", file=output)


def write_pages(version, repository):
    # 将清单和镜像放在同一版本目录，避免浏览器跨版本复用缓存。
    assets = PAGES / version
    assets.mkdir(parents=True)
    shutil.copyfile(RELEASE / "factory.bin", assets / "factory.bin")
    manifest = {
        "name": "envmon",
        "version": version,
        "new_install_improv_wait_time": 0,
        "builds": [{"chipFamily": "ESP32-C3", "parts": [{"path": "factory.bin", "offset": 0}]}],
    }
    (assets / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    shutil.copyfile("docs/breadboard.jpg", PAGES / "breadboard.jpg")
    page = Template(Path("docs/install.html").read_text(encoding="utf-8"))
    (PAGES / "index.html").write_text(page.substitute(version=version, repository=repository), encoding="utf-8")


def main(version, repository):
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", version) or len(version) > 31:
        sys.exit("固件版本必须为 v主版本.次版本.修订号，最长 31 字节")
    if BUILD.exists() or Path("sdkconfig").exists():
        sys.exit("发布构建需要不含 build 和 sdkconfig 的干净工作区")

    subprocess.run(["idf.py", "-D", f"PROJECT_VER={version}", "build", "merge-bin", "-o", "factory.bin"], check=True)
    config = json.loads((BUILD / "config/sdkconfig.json").read_text())
    if config["ENVMON_WIFI_SSID"] or config["ENVMON_WIFI_PASSWORD"]:
        sys.exit("禁止发布含预设 Wi-Fi 凭据的固件")

    RELEASE.mkdir()
    shutil.copyfile(BUILD / "factory.bin", RELEASE / "factory.bin")
    shutil.copyfile(BUILD / "esp32c3-envmon.bin", RELEASE / "ota.bin")
    write_licenses()
    with (RELEASE / "SHA256SUMS").open("w") as sums:
        for name in ("factory.bin", "ota.bin", "LICENSES.txt"):
            digest = hashlib.sha256((RELEASE / name).read_bytes()).hexdigest()
            print(f"{digest}  {name}", file=sums)
    write_pages(version, repository)


if __name__ == "__main__":
    main(*sys.argv[1:])
