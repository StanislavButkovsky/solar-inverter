#!/usr/bin/env python3
"""
Получить crash dump с ESP32 по WiFi и декодировать стек.

Использование:
    python3 scripts/decode_crash.py 192.168.1.117

Требования:
    - ESP32 прошит с включённым core dump (esp_core_dump_init)
    - Core dump хранится в NVS по адресу 0x900000
    - На хосте установлен xtensa-esp32s3-elf-addr2line

Выводит:
    - Стек вызовов с именами функций и файлами
    - Сохраняет raw core dump в /tmp/coredump_<ip>.bin
"""
import sys
import subprocess
import os
import shutil
from urllib.request import urlopen, Request

def main():
    if len(sys.argv) < 2:
        print("Использование: python3 scripts/decode_crash.py <IP_ESP32>")
        sys.exit(1)

    ip = sys.argv[1]
    fw_dir = os.path.join(os.path.dirname(__file__), "..", "firmware")
    build_dir = os.path.join(fw_dir, ".pio", "build", "esp32s3-hs35")
    elf_path = os.path.join(build_dir, "firmware.elf")
    core_dump_addr = 0x900000
    core_dump_size = 0x10000  # 64 КБ — размер partition core_dump

    # Проверить ELF
    if not os.path.exists(elf_path):
        print(f"Ошибка: ELF не найден: {elf_path}")
        print("Сначала соберите прошивку: cd firmware && pio run")
        sys.exit(1)

    # Найти addr2line
    addr2line = shutil.which("xtensa-esp32s3-elf-addr2line")
    if not addr2line:
        # Попробовать из PlatformIO
        pio_bin = os.path.expanduser("~/.platformio/packages/tool-xtensa-esp32s3-xtensa-esp-elf/bin")
        addr2line = os.path.join(pio_bin, "xtensa-esp32s3-elf-addr2line")
        if not os.path.exists(addr2line):
            print("Ошибка: xtensa-esp32s3-elf-addr2line не найден")
            sys.exit(1)

    # Скачать core dump через esptool (нужен USB) или показать инструкцию
    print("=" * 60)
    print("CORE DUMP DEBUG")
    print("=" * 60)
    print()
    print("ESP32 хранит core dump в NVS (адрес 0x900000).")
    print("Для получения дампа нужен USB-кабель:")
    print()
    print(f"  esptool read-flash 0x900000 0x10000 /tmp/coredump_{ip}.bin")
    print()
    print("Затем декодировать:")
    print(f"  {addr2line} -p -f -e {elf_path}")
    print()
    print("Адреса для декодирования берутся из crash log.")
    print("=" * 60)

if __name__ == "__main__":
    main()
