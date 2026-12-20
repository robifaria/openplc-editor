#!/usr/bin/env python3
"""Set the RTC of an M5Stack StamPLC running OpenPLC, over Modbus TCP.

Sends this computer's local time as seconds since 2000-01-01 00:00:00 to two
holding registers (%QW0 = high word, %QW1 = low word) in a single request.
The firmware writes the RTC and resets both registers to 0. The script then
reads the time back from the board to check it.

Usage:
    python3 set_rtc_time.py 192.168.1.50
    python3 set_rtc_time.py 192.168.1.50 --port 502 --unit 1

Needs only the Python 3 standard library.
"""
import argparse
import datetime
import socket
import struct
import sys
import time

EPOCH = datetime.datetime(2000, 1, 1)

# Modbus addresses used by the StamPLC HAL (see STAMPLC.md).
REG_SET_TIME = 0      # holding registers 0-1  -> %QW0, %QW1
REG_TIME = 3          # input registers 3-4    -> %IW3 (HHMM), %IW4 (weekday)
DI_RTC_OK = 11        # discrete input 11      -> %IX1.3

WEEKDAYS = ["", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"]


class ModbusError(Exception):
    pass


def request(host, port, unit, pdu, timeout):
    """Send one Modbus TCP request and return the response PDU."""
    mbap = struct.pack(">HHHB", 1, 0, len(pdu) + 1, unit)
    with socket.create_connection((host, port), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall(mbap + pdu)
        data = b""
        while len(data) < 7:
            chunk = s.recv(260)
            if not chunk:
                break
            data += chunk
        if len(data) < 7:
            raise ModbusError(f"incomplete response: {data.hex(' ')}")
        length = struct.unpack(">H", data[4:6])[0]
        while len(data) < 6 + length:
            chunk = s.recv(260)
            if not chunk:
                break
            data += chunk
    reply = data[7:6 + length]
    if not reply:
        raise ModbusError(f"empty response: {data.hex(' ')}")
    if reply[0] == pdu[0] | 0x80:
        code = reply[1] if len(reply) > 1 else "?"
        raise ModbusError(f"the board answered with Modbus exception {code}")
    if reply[0] != pdu[0]:
        raise ModbusError(f"unexpected response: {data.hex(' ')}")
    return reply


def write_registers(host, port, unit, address, values, timeout):
    """Function 0x10, Write Multiple Registers."""
    payload = b"".join(struct.pack(">H", v) for v in values)
    pdu = struct.pack(">BHHB", 0x10, address, len(values), len(payload)) + payload
    request(host, port, unit, pdu, timeout)


def read_input_registers(host, port, unit, address, count, timeout):
    """Function 0x04, Read Input Registers."""
    reply = request(host, port, unit, struct.pack(">BHH", 0x04, address, count), timeout)
    return list(struct.unpack(f">{count}H", reply[2:2 + 2 * count]))


def read_discrete_input(host, port, unit, address, timeout):
    """Function 0x02, Read Discrete Inputs (one bit)."""
    reply = request(host, port, unit, struct.pack(">BHH", 0x02, address, 1), timeout)
    return reply[2] & 1


def main():
    p = argparse.ArgumentParser(description="Set the RTC of an M5Stack StamPLC over Modbus TCP.")
    p.add_argument("host", help="IP address of the StamPLC, e.g. 192.168.1.50")
    p.add_argument("--port", type=int, default=502, help="Modbus TCP port (default 502)")
    p.add_argument("--unit", type=int, default=1, help="Modbus slave ID (default 1)")
    p.add_argument("--timeout", type=float, default=3.0, help="timeout in seconds (default 3)")
    args = p.parse_args()

    now = datetime.datetime.now().replace(microsecond=0)
    value = int((now - EPOCH).total_seconds())
    high, low = value >> 16, value & 0xFFFF
    print(f"Computer time: {now:%Y-%m-%d %H:%M:%S}")
    print(f"Value sent:    {value} (%QW0 = {high}, %QW1 = {low})")

    try:
        write_registers(args.host, args.port, args.unit, REG_SET_TIME, [high, low], args.timeout)
        time.sleep(1.0)  # the firmware reads the RTC every 500 ms
        hhmm, weekday = read_input_registers(args.host, args.port, args.unit, REG_TIME, 2, args.timeout)
        rtc_ok = read_discrete_input(args.host, args.port, args.unit, DI_RTC_OK, args.timeout)
    except (OSError, ModbusError) as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 1

    day = WEEKDAYS[weekday] if 1 <= weekday <= 7 else f"? ({weekday})"
    print(f"Board time:    {hhmm // 100:02d}:{hhmm % 100:02d}, {day}, RTC valid = {rtc_ok}")
    if not rtc_ok:
        print("WARNING: the board reports the RTC as not valid.", file=sys.stderr)
        return 2
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
