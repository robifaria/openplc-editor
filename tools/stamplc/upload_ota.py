#!/usr/bin/env python3
"""Upload a compiled OpenPLC program to an M5Stack StamPLC over the network (OTA).

Compile the project in the OpenPLC Editor as usual (no need to upload by USB), then:

    python3 upload_ota.py 192.168.1.50                 # project in the current folder
    python3 upload_ota.py 192.168.1.50 ~/my_project    # or give the project folder

The script:
  1. reads the firmware the editor compiled and the password from the project (the
     Wi-Fi password, or on an Ethernet project its upload password);
  2. asks the PLC for its state over Modbus TCP; OTA is only accepted in STOP, so if
     the PLC is in RUN it offers to stop it (all outputs switch off);
  3. connects to the StamPLC (TCP 3232) and sends the firmware;
  4. waits for the StamPLC to restart with the new program, in RUN.

This computer opens every connection, in the same direction as Modbus, so it also works
when the StamPLC is on an IoT network that cannot reach the computer. The password
never travels: both sides prove they know it with challenge-response (PBKDF2 and
HMAC-SHA256, fresh random numbers each time), the firmware travels encrypted with a key
derived from it for this session only, and the StamPLC checks the firmware's SHA-256,
signed with the password, before accepting it. Three wrong passwords lock OTA for a minute.

It works over Wi-Fi and over Ethernet (W5500). An Ethernet project needs an upload
password, set with set_network.py; without one, upload by USB.

Needs only the Python 3 standard library.
"""
import argparse
import datetime
import hashlib
import hmac
import json
import os
import socket
import struct
import sys
import time

BOARD = "M5Stack StamPLC"
BIN_REL = ("build", BOARD, "examples", "Baremetal", "build", "esp32.esp32.esp32s3",
           "Baremetal.ino.bin")

FC_STATUS = 0x46     # OpenPLC: PLC status (run/stop state, scan counter, uptime)
FC_SET_STATE = 0x4B  # OpenPLC: set run/stop (0 = STOP, 1 = RUN)
STATE_NAMES = {0: "STOP", 1: "RUN", 2: "ERROR"}
STOPPED, RUNNING = 0, 1
OK = 0x7E            # OpenPLC status byte for success (MB_DEBUG_SUCCESS)


def fail(msg):
    print("ERROR: " + msg)
    sys.exit(1)


def ask_yes_no(question, default):
    hint = "yes" if default else "no"
    while True:
        try:
            answer = input("%s (yes/no) [%s]: " % (question, hint)).strip().lower()
        except EOFError:
            answer = ""
        if not answer:
            return default
        if answer in ("y", "yes", "s", "si", "sí"):
            return True
        if answer in ("n", "no"):
            return False


# --- Project -----------------------------------------------------------------------

def read_project(project):
    cfg_path = os.path.join(project, "devices", "configuration.json")
    try:
        with open(cfg_path, encoding="utf-8") as f:
            cfg = json.load(f)
    except FileNotFoundError:
        fail("%s not found: is %s an OpenPLC project?" % (cfg_path, project))
    except json.JSONDecodeError as e:
        fail("%s is not valid JSON: %s" % (cfg_path, e))

    board = cfg.get("deviceBoard")
    if board != BOARD:
        fail("the project board is %r, not %r" % (board, BOARD))
    net = (cfg.get("vendorScreenDataByBoard", {}).get(BOARD, {}).get("network")
           or cfg.get("vendorScreenData", {}).get("network") or {})
    iface = net.get("interface")
    if iface == "Wi-Fi":
        password = net.get("wifi_password") or ""
        if len(password) < 8:
            fail("the project has no Wi-Fi password: the StamPLC disables OTA on open networks")
    elif iface == "Ethernet":
        password = net.get("upload_password") or ""
        if len(password) < 8:
            fail("the project is on Ethernet and has no upload password: set one with\n"
                 "  set_network.py, then compile and upload by USB once")
    else:
        fail("the project has no network interface set (Wi-Fi or Ethernet)")

    bin_path = os.path.join(project, *BIN_REL)
    if not os.path.isfile(bin_path):
        fail("compiled firmware not found:\n  %s\nCompile the project in the editor first."
             % bin_path)
    return password, bin_path


# --- OTA protocol (same as the StamPLC HAL) --------------------------------------------

OTA_ITERATIONS = 10000
OTA_ERRORS = {
    1: "wrong password (the project's password is not the one in the firmware)",
    2: "OTA is locked for a minute after three wrong passwords",
    3: "the PLC is not in STOP",
    4: "the firmware is too big or empty, or the StamPLC could not start the update",
    5: "the transfer stopped (timeout)",
    6: "the firmware arrived corrupted (SHA-256 does not match); nothing was changed",
    7: "flash write failed or the firmware is not valid for this board",
}


def recv_exact(sock, n):
    data = b""
    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise ConnectionError("connection closed by the StamPLC")
        data += chunk
    return data


def mac(key, *parts):
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


def keystream_xor(key, data):
    """Encrypts / decrypts: data XOR HMAC(key, 0) | HMAC(key, 1) | ..."""
    base = hmac.new(key, digestmod=hashlib.sha256)
    blocks = []
    for n in range((len(data) + 31) // 32):
        h = base.copy()
        h.update(struct.pack(">I", n))
        blocks.append(h.digest())
    stream = b"".join(blocks)[:len(data)]
    return (int.from_bytes(data, "big") ^ int.from_bytes(stream, "big")).to_bytes(len(data), "big")


def ota_send(args, password, firmware):
    """Returns 0 if the StamPLC accepted the firmware, otherwise an error code."""
    with socket.create_connection((args.ip, args.ota_port), timeout=10) as s:
        s.settimeout(10)
        hello = recv_exact(s, 53)
        if hello[:4] != b"SOTA" or hello[4] != 1:
            raise ConnectionError("this is not a StamPLC OTA service (or an older version)")
        salt, nonce = hello[5:21], hello[21:53]
        print("Deriving the key...")
        key = hashlib.pbkdf2_hmac("sha256", password.encode(), salt, OTA_ITERATIONS)
        cnonce = os.urandom(16)
        head = struct.pack(">I", len(firmware)) + hashlib.sha256(firmware).digest()
        s.sendall(head + cnonce + mac(key, b"AUTH", nonce, cnonce, head))

        status = recv_exact(s, 1)[0]
        if status != 0:
            return status
        if not hmac.compare_digest(recv_exact(s, 32), mac(key, b"DEV", nonce, cnonce)):
            raise ConnectionError("the device did not prove it knows the password: is it your StamPLC?")
        print("Password accepted by the StamPLC.")

        data = keystream_xor(mac(key, b"ENC", nonce, cnonce), firmware)
        total, sent, step = len(data), 0, 16384
        while sent < total:
            s.sendall(data[sent:sent + step])
            sent = min(total, sent + step)
            sys.stdout.write("\rSending: %3d%%  (%d / %d bytes)" % (sent * 100 // total, sent, total))
            sys.stdout.flush()
        print()
        s.settimeout(30)  # the StamPLC checks the hash and finishes writing
        return recv_exact(s, 1)[0]


# --- Modbus TCP: OpenPLC run/stop function codes ------------------------------------

def modbus(host, port, unit, pdu, timeout):
    mbap = struct.pack(">HHHB", 1, 0, len(pdu) + 1, unit)
    with socket.create_connection((host, port), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall(mbap + pdu)
        head = b""
        while len(head) < 7:
            chunk = s.recv(7 - len(head))
            if not chunk:
                raise ConnectionError("connection closed by the PLC")
            head += chunk
        length = struct.unpack(">H", head[4:6])[0] - 1
        body = b""
        while len(body) < length:
            chunk = s.recv(length - len(body))
            if not chunk:
                raise ConnectionError("connection closed by the PLC")
            body += chunk
    if not body or body[0] != pdu[0]:
        raise ConnectionError("unexpected reply %s" % body.hex())
    return body


def get_status(args):
    """Returns (state, scan_counter, uptime_ms)."""
    r = modbus(args.ip, args.modbus_port, args.unit, bytes([FC_STATUS]), args.timeout)
    if len(r) < 11 or r[1] != OK:
        raise ConnectionError("bad status reply %s" % r.hex())
    scan, uptime = struct.unpack(">II", r[3:11])
    return r[2], scan, uptime


def set_state(args, state):
    r = modbus(args.ip, args.modbus_port, args.unit, bytes([FC_SET_STATE, state]),
               args.timeout)
    if len(r) < 3 or r[1] != OK:
        raise ConnectionError("run/stop refused, reply %s" % r.hex())


def wait_state(args, wanted, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if get_status(args)[0] == wanted:
                return True
        except OSError:
            pass
        time.sleep(0.3)
    return False


def back_to_run(args):
    if args.yes or ask_yes_no("Put the PLC back in RUN?", True):
        try:
            set_state(args, RUNNING)
            print("PLC in RUN." if wait_state(args, RUNNING, 3) else
                  "The PLC did not report RUN: check it in the editor.")
        except OSError as e:
            print("Could not put it in RUN: %s" % e)


# --- Main ------------------------------------------------------------------------------

def main():
    p = argparse.ArgumentParser(
        description="Upload a compiled OpenPLC program to an M5Stack StamPLC over Wi-Fi (OTA).")
    p.add_argument("ip", help="IP address of the StamPLC (shown on its screen)")
    p.add_argument("project", nargs="?", default=".",
                   help="OpenPLC project folder (default: current folder)")
    p.add_argument("--bin", help="firmware file (default: the one the editor compiled)")
    p.add_argument("--yes", action="store_true", help="do not ask: stop the PLC, and put it back in RUN if the upload fails")
    p.add_argument("--ota-port", type=int, default=3232, help="OTA port of the StamPLC (3232)")
    p.add_argument("--modbus-port", type=int, default=502, help="Modbus TCP port (502)")
    p.add_argument("--unit", type=int, default=1, help="Modbus slave ID (1)")
    p.add_argument("--timeout", type=float, default=3.0, help="Modbus timeout, seconds (3)")
    args = p.parse_args()

    project = os.path.abspath(os.path.expanduser(args.project))
    password, bin_path = read_project(project)
    if args.bin:
        bin_path = os.path.abspath(os.path.expanduser(args.bin))
        if not os.path.isfile(bin_path):
            fail("%s not found" % bin_path)

    stamp = datetime.datetime.fromtimestamp(os.path.getmtime(bin_path))
    print("Project:  %s" % project)
    print("Firmware: %s" % bin_path)
    print("          %d bytes, compiled %s" % (os.path.getsize(bin_path),
                                                stamp.strftime("%Y-%m-%d %H:%M")))
    print("StamPLC:  %s" % args.ip)

    # 1. State of the PLC
    try:
        state, _, uptime = get_status(args)
    except OSError as e:
        fail("no answer over Modbus TCP from %s:%d (%s)" % (args.ip, args.modbus_port, e))
    print("PLC state: %s (up %d s)" % (STATE_NAMES.get(state, state), uptime // 1000))

    if state != STOPPED:
        print("OTA is only accepted in STOP. Stopping the PLC switches off all its outputs.")
        if not args.yes and not ask_yes_no("Stop the PLC now?", False):
            print("Nothing sent.")
            return 1
        try:
            set_state(args, STOPPED)
        except OSError as e:
            fail("could not stop the PLC: %s" % e)
        if not wait_state(args, STOPPED, 3):
            fail("the PLC did not report STOP")
        print("PLC in STOP.")
        time.sleep(0.5)  # the OTA service opens within a few hundred milliseconds

    # 2. Send the firmware
    with open(bin_path, "rb") as f:
        firmware = f.read()
    print("Sending the firmware (the board restarts by itself when it is done)...")
    try:
        rc = ota_send(args, password, firmware)
    except OSError as e:
        print("\nThe upload failed: %s" % e)
        rc = -1
    if rc != 0:
        if rc > 0:
            print("The StamPLC refused it: %s." % OTA_ERRORS.get(rc, "error %d" % rc))
        print("The StamPLC keeps the program it had. If it did not answer at all, check that")
        print("it is on Wi-Fi, not Ethernet, and that its firmware has OTA (the first time,")
        print("upload by USB).")
        back_to_run(args)
        return 1

    # 3. Wait for the restart with the new program
    print("Upload done. Waiting for the StamPLC to restart...")
    time.sleep(3)
    end = time.time() + 45
    while time.time() < end:
        try:
            state, _, uptime = get_status(args)
            if uptime < 60000:
                print("Back after %.1f s, new program in %s." % (uptime / 1000.0,
                                                                  STATE_NAMES.get(state, state)))
                return 0
        except OSError:
            pass
        time.sleep(1)
    print("The StamPLC did not answer after the upload: look at its screen.")
    return 1


if __name__ == "__main__":
    sys.exit(main())
