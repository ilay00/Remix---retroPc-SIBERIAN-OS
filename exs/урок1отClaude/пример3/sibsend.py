#!/usr/bin/env python3
"""sibsend.py - отправка файлов с компьютера на SD-карту Siberian OS через ESP32 (по USB-кабелю), карту доставать не нужно.

На плате (в оболочке):   RX                (скорость 115200)
                         RX 500000         (250000, 500000, 750000, 1500000 - быстрее)
На компьютере:           Windows: python sibsend.py COM5 FILE1 [FILE2 ...] [--baud 500000]
                         Linux:   python3 sibsend.py /dev/ttyUSB0 payload.bin --name BOOT.BIN
                         auto вместо порта: найти единственный USB-порт самому (python3 sibsend.py auto FILE)
                         python3 sibsend.py --list  - показать порты
                         (на Linux порт называется /dev/ttyUSB0 или /dev/ttyACM0, COM5 там не бывает;
                          если "Permission denied": sudo usermod -aG dialout $USER и перелогиниться,
                          или разово sudo chmod 666 /dev/ttyUSB0)

* ЗАКРОЙ монитор порта Arduino IDE - порт должен быть свободен.
* Скорость --baud должна совпадать с аргументом RX на плате.
* Порядок любой: можно сначала скрипт (он ждёт плату до 2 минут), потом на плате RX; можно наоборот (плата ждёт 90 с).
  Лучше сначала скрипт: на некоторых платах ESP32 перезагружается при открытии порта (экран гаснет), и тогда RX нужно вводить уже после.
  Во время передачи экран замирает.
* Имена файлов в корне карты по формату 8.3 (до 8 букв + до 3 в расширении); если имя файла длиннее - укажи --name.
* Установка: pip install pyserial
"""
import argparse
import os
import struct
import sys
import time
import zlib

try:
    import serial
except ImportError:
    sys.exit("Нужен pyserial:  pip install pyserial")

BLOCK = 4096
MAGIC = 0xA5


# CRC16-CCITT (поли 0x1021, начало FFFF), по таблице
_T = []
for i in range(256):
    c = i << 8
    for _ in range(8):
        c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    _T.append(c)


def crc16(data, crc=0xFFFF):
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ _T[(crc >> 8) ^ b]
    return crc


class Link:
    def __init__(self, ser):
        self.ser = ser
        self.buf = bytearray()

    def send(self, typ, payload=b""):
        head = bytes([typ]) + struct.pack("<H", len(payload))
        crc = crc16(payload, crc16(head))
        self.ser.write(bytes([MAGIC]) + head + payload + struct.pack("<H", crc))
        self.ser.flush()

    def recv(self, timeout):
        """Вернуть (тип, данные) или None, если за timeout секунд целого кадра нет. Мусор и битые кадры пропускаются."""
        end = time.time() + timeout
        while True:
            fr = self._parse()
            if fr:
                return fr
            left = end - time.time()
            if left <= 0:
                return None
            self.ser.timeout = min(left, 0.05)
            chunk = self.ser.read(256)
            if chunk:
                self.buf += chunk

    def _parse(self):
        b = self.buf
        while True:
            i = b.find(MAGIC)
            if i < 0:
                b.clear()
                return None
            if i:
                del b[:i]
            if len(b) < 4:
                return None
            n = b[2] | (b[3] << 8)
            if n > BLOCK + 8:
                del b[:1]
                continue
            if len(b) < 4 + n + 2:
                return None
            body = bytes(b[1:4 + n])
            crc = b[4 + n] | (b[5 + n] << 8)
            if crc16(body) == crc:
                typ = b[1]
                payload = bytes(b[4:4 + n])
                del b[:6 + n]
                return typ, payload
            del b[:1]                                   # не кадр: ищем следующую метку


def list_ports():
    from serial.tools import list_ports as lp
    res = []
    for p in lp.comports():
        res.append((p.device, p.description or ""))
    return res


def pick_port(name):
    """'auto' -> единственный USB-порт; иначе проверить, что имя похоже на существующий порт, и подсказать."""
    ports = list_ports()
    usb = [d for d, desc in ports if "USB" in d.upper() or "ACM" in d.upper() or "USB" in desc.upper() or "UART" in desc.upper()]
    if name.lower() == "auto":
        if len(usb) == 1:
            print("Порт: %s" % usb[0])
            return usb[0]
        if not ports:
            sys.exit("Последовательных портов нет. ESP32 по USB подключена? (на Linux: ls /dev/ttyUSB* /dev/ttyACM*)")
        sys.exit("Не удалось выбрать порт сам. Найдены:\n  " + "\n  ".join("%s  %s" % (d, desc) for d, desc in ports) +
                 "\nУкажи нужный первым аргументом.")
    if sys.platform != "win32" and name.upper().startswith("COM"):
        hint = ("Найдены: " + ", ".join(d for d, _ in ports)) if ports else "Портов не найдено (ESP32 подключена по USB?)"
        sys.exit("На Linux/macOS порт называется не %s, а /dev/ttyUSB0 или /dev/ttyACM0 (или попробуй 'auto').\n%s" % (name, hint))
    return name


def to83(path):
    name = os.path.basename(path).upper()
    base, dot, ext = name.rpartition(".") if "." in name else (name, "", "")
    if len(base) > 8 or len(ext) > 3 or not base:
        sys.exit("Имя '%s' не подходит под 8.3 (до 8 букв + до 3 в расширении). Укажи --name." % os.path.basename(path))
    return name


def main():
    ap = argparse.ArgumentParser(description="Отправка файлов на SD-карту Siberian OS через ESP32 (на плате: команда RX).")
    ap.add_argument("port", help="порт ESP32: COM5, /dev/ttyUSB0, или auto (найти самому); --list покажет порты")
    ap.add_argument("files", nargs="*", help="файлы")
    ap.add_argument("--baud", type=int, default=115200, choices=[115200, 250000, 500000, 750000, 1500000],
                    help="скорость, как в команде RX на плате (по умолчанию 115200)")
    ap.add_argument("--name", help="имя на карте (только для одного файла), например BOOT.BIN")
    ap.add_argument("--no-reset-guard", action="store_true", help="(не используется, оставлено для совместимости)")
    if "--list" in sys.argv[1:]:
        ps = list_ports()
        print("\n".join("%s  %s" % p for p in ps) if ps else "Последовательных портов нет")
        sys.exit(0)
    args = ap.parse_args()
    if not args.files:
        sys.exit("Укажи хотя бы один файл (python3 sibsend.py PORT FILE ...)")
    args.port = pick_port(args.port)
    if args.name and len(args.files) != 1:
        sys.exit("--name можно только для одного файла")

    jobs = []
    for f in args.files:
        if not os.path.isfile(f):
            sys.exit("Нет файла: " + f)
        data = open(f, "rb").read()
        if len(data) > 16 * 1024 * 1024:
            sys.exit("Файл больше 16 МБ: " + f)
        jobs.append((args.name.upper() if args.name else to83(f), data))

    ser = serial.Serial()
    ser.port = args.port
    ser.baudrate = args.baud
    # DTR и RTS обе в "покое" (высокие): так автосброс платы не срабатывает. Опускать только одну из них нельзя - это и есть сброс ESP32.
    ser.dtr = True
    ser.rts = True
    ser.timeout = 0.05
    ser.write_timeout = 10
    try:
        ser.open()
    except (serial.SerialException, OSError) as e:
        hint = ""
        if "ermission" in str(e):
            hint = "\nНет прав на порт: sudo usermod -aG dialout $USER (потом перелогиниться) или разово sudo chmod 666 %s" % args.port
        sys.exit("Не открывается порт %s: %s\n(закрой монитор порта Arduino IDE, она тоже держит порт)%s" % (args.port, e, hint))
    link = Link(ser)

    # если ESP32 всё-таки перезагрузилась от открытия порта, она пишет загрузочный текст: подождём, пока загрузится
    time.sleep(0.4)
    boot = ser.read(4096)
    if boot and (b"rst:" in boot or b"Siberian" in boot or b"ets " in boot or b"boot:" in boot):
        print("ESP32 перезагрузилась при открытии порта (так бывает на некоторых платах) - жду, пока загрузится...")
        time.sleep(3.0)
        ser.reset_input_buffer()

    print("Жду плату. На плате введи:  RX%s   (скрипт ждёт до 2 минут)" % ("" if args.baud == 115200 else " %d" % args.baud))
    ready = None
    t_end = time.time() + 120
    while time.time() < t_end and not ready:
        link.send(ord("H"), b"SIB")
        fr = link.recv(0.4)
        while fr:
            if fr[0] == ord("R"):
                ready = fr[1]
                break
            fr = link.recv(0.01)
    if not ready:
        sys.exit("Плата не отвечает. Проверь: команда RX введена на плате? скорость совпадает? порт тот же, что в Arduino IDE?\n"
                 "Если экран платы погас/показал заставку - ESP32 перезагрузилась от открытия порта: запусти скрипт, и ТОЛЬКО ПОСЛЕ ЭТОГО вводи RX.")
    print("Связь есть.")

    failed = 0
    for name, data in jobs:
        size = len(data)
        t0 = time.time()
        # заголовок файла
        hdr = struct.pack("<I", size) + name.encode("ascii") + b"\0"
        for attempt in range(8):
            link.send(ord("F"), hdr)
            fr = link.recv(2.0)
            while fr and not (fr[0] == ord("K") and fr[1][:1] == b"F") and fr[0] != ord("X"):
                fr = link.recv(0.01)
            if fr and fr[0] == ord("K"):
                break
            if fr and fr[0] == ord("X"):
                sys.exit("Плата отклонила файл %s (код %d)" % (name, struct.unpack("<i", fr[1])[0]))
        else:
            sys.exit("Нет ответа на заголовок файла " + name)

        nblocks = (size + BLOCK - 1) // BLOCK
        for seq in range(nblocks):
            chunk = data[seq * BLOCK:(seq + 1) * BLOCK]
            payload = struct.pack("<H", seq & 0xFFFF) + chunk
            for attempt in range(10):
                link.send(ord("D"), payload)
                wait = 3.0 + len(chunk) * 10.0 / args.baud
                ok = False
                end = time.time() + wait
                while time.time() < end:
                    fr = link.recv(max(0.01, end - time.time()))
                    if not fr:
                        break
                    if fr[0] == ord("K") and fr[1][:1] == b"D" and len(fr[1]) >= 3 and struct.unpack("<H", fr[1][1:3])[0] == (seq & 0xFFFF):
                        ok = True
                        break
                    if fr[0] == ord("X"):
                        sys.exit("Плата сообщила об ошибке при передаче %s (код %d)" % (name, struct.unpack("<i", fr[1])[0]))
                    if fr[0] == ord("N"):
                        break                            # просят повторить
                if ok:
                    break
            else:
                sys.exit("Не удалось передать блок %d файла %s" % (seq, name))
            done = min(size, (seq + 1) * BLOCK)
            sys.stdout.write("\r%-12s %3d%%  %d / %d байт" % (name, 100 * done // max(1, size), done, size))
            sys.stdout.flush()

        link.send(ord("E"), struct.pack("<I", zlib.crc32(data) & 0xFFFFFFFF))
        code = None
        end = time.time() + 20 + size / 50000.0          # запись на SD может занять время
        while time.time() < end:
            fr = link.recv(0.5)
            if fr and fr[0] == ord("Z"):
                code = struct.unpack("<i", fr[1])[0]
                break
            if fr and fr[0] == ord("X"):
                code = struct.unpack("<i", fr[1])[0]
                break
        dt = max(0.001, time.time() - t0)
        if code == 0:
            print("\r%-12s готово: %d байт за %.1f с (%.1f КБ/с)%s" % (name, size, dt, size / dt / 1024.0, " " * 10))
        else:
            failed += 1
            print("\r%-12s ОШИБКА: %s" % (name, "нет ответа" if code is None else
                                           "контрольная сумма" if code == 1000 else
                                           "размер" if code == 1001 else "код %d" % code))

    link.send(ord("Q"))
    fr = link.recv(2.0)
    ser.close()
    print("Готово." if not failed else "Готово, но с ошибками: %d" % failed)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
