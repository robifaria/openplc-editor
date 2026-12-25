#!/usr/bin/env python3
"""Set the network of an OpenPLC Editor project (Wi-Fi or Ethernet, DHCP or fixed IP).

The editor has no network form for boards added through hals.json (such as the M5Stack
StamPLC), so the settings live in the project's devices/configuration.json, in two places:
"vendorScreenData" and "vendorScreenDataByBoard[<deviceBoard>]". This script asks for
them and writes both, keeping a backup of the previous file.

Close the editor first: it rewrites configuration.json when it saves the project.
Then reopen the project, compile and upload.

Usage:
    python3 set_network.py                 # project in the current folder
    python3 set_network.py ~/my_project    # or give the project folder
    python3 set_network.py --show          # only show the current settings

Needs only the Python 3 standard library.
"""
import argparse
import datetime
import getpass
import ipaddress
import json
import os
import shutil
import subprocess
import sys

STATIC_KEYS = ("ip_address", "gateway", "subnet", "dns")


def fail(msg):
    print("ERROR: " + msg)
    sys.exit(1)


def load(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except FileNotFoundError:
        fail("%s not found. Run this in the project folder or give its path." % path)
    except json.JSONDecodeError as e:
        fail("%s is not valid JSON (%s)." % (path, e))


def show(net):
    if not net:
        print("  (no network settings)")
        return
    for key in ("enabled", "interface", "wifi_ssid", "wifi_password", "upload_password",
                "enable_dhcp", "ip_address", "subnet", "gateway", "dns", "mac_address"):
        if key in net:
            secret = key in ("wifi_password", "upload_password")
            value = "***" if secret and net[key] else net[key]
            print("  %-15s %s" % (key, value))


def ask(prompt, default=None):
    suffix = " [%s]" % default if default not in (None, "") else ""
    answer = input("%s%s: " % (prompt, suffix)).strip()
    return answer if answer else (default or "")


def ask_choice(prompt, choices, default):
    while True:
        answer = ask("%s (%s)" % (prompt, "/".join(choices)), default)
        for c in choices:
            if answer.lower() == c.lower():
                return c
        print("  Please answer one of: " + ", ".join(choices))


def ask_yes_no(prompt, default):
    return ask_choice(prompt, ["yes", "no"], "yes" if default else "no") == "yes"


def ask_ip(prompt, default=None, required=True):
    while True:
        answer = ask(prompt, default)
        if not answer and not required:
            return ""
        try:
            return str(ipaddress.IPv4Address(answer))
        except ipaddress.AddressValueError:
            print("  Not an IPv4 address, e.g. 192.168.1.50")


def read_masked(prompt):
    """Read a password showing one '*' per character (typed or pasted); Backspace deletes."""
    if not sys.stdin.isatty():
        return getpass.getpass(prompt)
    try:
        import termios
        import tty
    except ImportError:  # Windows
        return getpass.getpass(prompt)
    fd = sys.stdin.fileno()
    old = termios.tcgetattr(fd)
    sys.stdout.write(prompt)
    sys.stdout.flush()
    chars = []
    try:
        tty.setraw(fd)
        while True:
            ch = sys.stdin.read(1)
            if ch in ("\r", "\n"):
                break
            if ch == "\x03":  # Ctrl+C
                raise KeyboardInterrupt
            if ch == "\x04" and not chars:  # Ctrl+D
                raise EOFError
            if ch in ("\x7f", "\x08"):  # Backspace
                if chars:
                    chars.pop()
                    sys.stdout.write("\b \b")
                    sys.stdout.flush()
                continue
            if ch == "\x1b":  # arrows and other escape sequences: ignored
                while True:
                    c = sys.stdin.read(1)
                    if c.isalpha() or c == "~":
                        break
                continue
            if ch < " ":
                continue
            chars.append(ch)
            sys.stdout.write("*")
            sys.stdout.flush()
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, old)
        sys.stdout.write("\n")
        sys.stdout.flush()
    return "".join(chars)


def ask_password(current):
    """Password typed twice; returns None to keep the current one."""
    while True:
        if current:
            print("  Enter alone keeps the current password (%d characters)." % len(current))
        first = read_masked("Wi-Fi password: ")
        if not first:
            if current:
                print("  Keeping the current password.")
                return None
            if ask_yes_no("No password: is it an open network?", False):
                return ""
            continue
        second = read_masked("Repeat the password: ")
        if first != second:
            print("  The two entries do not match. Try again.")
            continue
        print("  Password: %d characters." % len(first))
        warnings = []
        if first != first.strip():
            warnings.append("it starts or ends with a space")
        if not 8 <= len(first) <= 63:
            warnings.append("Wi-Fi (WPA2) passwords have 8 to 63 characters")
        for w in warnings:
            print("  Warning: " + w + ".")
        if warnings and not ask_yes_no("Use it anyway?", False):
            continue
        if ask_yes_no("Show it to check it?", False):
            print("  [%s]" % first)
            if not ask_yes_no("Is it right?", True):
                continue
        return first


def ask_upload_password(current):
    """Upload password for an Ethernet project, typed twice; None keeps the current one."""
    print("  Program upload over the network (upload_ota.py) needs a password of its own on")
    print("  Ethernet: 8 to 63 characters, without \" or \\.")
    while True:
        if current:
            print("  Enter alone keeps the current one (%d characters)." % len(current))
        first = read_masked("Upload password: ")
        if not first:
            if current:
                print("  Keeping the current upload password.")
                return None
            if ask_yes_no("No upload password: upload only by USB?", False):
                return ""
            continue
        if not 8 <= len(first) <= 63 or '"' in first or "\\" in first:
            print("  It needs 8 to 63 characters, without \" or \\. Try again.")
            continue
        second = read_masked("Repeat it: ")
        if first != second:
            print("  The two entries do not match. Try again.")
            continue
        print("  Upload password: %d characters." % len(first))
        if ask_yes_no("Show it to check it?", False):
            print("  [%s]" % first)
            if not ask_yes_no("Is it right?", True):
                continue
        return first


def nearby_networks():
    """2.4 GHz networks seen by this computer (nmcli, Linux), strongest first. Empty if unknown."""
    if not shutil.which("nmcli"):
        return []
    try:
        out = subprocess.run(["nmcli", "-t", "-e", "no", "-f", "FREQ,SIGNAL,SSID", "dev", "wifi", "list"],
                             capture_output=True, text=True, timeout=15).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    best = {}
    for line in out.splitlines():
        parts = line.split(":", 2)
        if len(parts) != 3 or not parts[2]:
            continue
        freq, signal, ssid = parts
        try:
            mhz = int(freq.split()[0])
            sig = int(signal)
        except ValueError:
            continue
        if 2400 <= mhz < 2500 and sig > best.get(ssid, -1):
            best[ssid] = sig
    return sorted(best.items(), key=lambda kv: -kv[1])


def ask_ssid(current):
    nets = nearby_networks()
    if nets:
        print("  2.4 GHz networks seen by this computer:")
        for i, (ssid, sig) in enumerate(nets[:15], 1):
            print("    %2d) %s  (%d%%)" % (i, ssid, sig))
    while True:
        answer = ask("Wi-Fi network name (SSID)" + (" or number" if nets else ""), current)
        if answer.isdigit() and nets and 1 <= int(answer) <= min(len(nets), 15):
            answer = nets[int(answer) - 1][0]
        if answer:
            print("  Network: [%s]" % answer)
            return answer
        print("  The network name is required.")


def main():
    parser = argparse.ArgumentParser(description="Set the network of an OpenPLC project.")
    parser.add_argument("project", nargs="?", default=".", help="project folder (default: current folder)")
    parser.add_argument("--show", action="store_true", help="only show the current settings")
    args = parser.parse_args()

    path = os.path.join(os.path.expanduser(args.project), "devices", "configuration.json")
    config = load(path)
    board = config.get("deviceBoard")
    if not board:
        fail("no deviceBoard in %s: select a board in the editor and save the project first." % path)

    by_board = config.setdefault("vendorScreenDataByBoard", {}).setdefault(board, {})
    current = dict(by_board.get("network") or config.get("vendorScreenData", {}).get("network") or {})

    print("Project: %s" % os.path.abspath(os.path.expanduser(args.project)))
    print("Board:   %s" % board)
    print("Current network:")
    show(current)
    if args.show:
        return

    print()
    print("Close the OpenPLC Editor before continuing: it rewrites this file when it saves.")
    if not ask_yes_no("Is the editor closed?", False):
        print("Nothing changed.")
        return

    net = dict(current)  # keeps keys this script does not ask for (mac_address...)
    net["enabled"] = True
    net["interface"] = ask_choice("Interface", ["Wi-Fi", "Ethernet"], current.get("interface", "Wi-Fi"))

    if net["interface"] == "Wi-Fi":
        print("  The ESP32 only joins 2.4 GHz networks.")
        net["wifi_ssid"] = ask_ssid(current.get("wifi_ssid"))
        password = ask_password(current.get("wifi_password", ""))
        if password is not None:
            net["wifi_password"] = password
    else:
        password = ask_upload_password(current.get("upload_password", ""))
        if password == "":
            net.pop("upload_password", None)
        elif password is not None:
            net["upload_password"] = password

    net["enable_dhcp"] = ask_yes_no("Get the address by DHCP?", current.get("enable_dhcp", True))
    if net["enable_dhcp"]:
        for key in STATIC_KEYS:
            net.pop(key, None)
    else:
        print("  Use an address the router does not hand out: outside its DHCP range, or one")
        print("  no device uses. A DHCP reservation in the router is the alternative.")
        net["ip_address"] = ask_ip("IP address", current.get("ip_address"))
        net["subnet"] = ask_ip("Subnet mask", current.get("subnet", "255.255.255.0"))
        net["gateway"] = ask_ip("Gateway (router)", current.get("gateway"))
        net["dns"] = ask_ip("DNS server", current.get("dns") or net["gateway"])

    print()
    print("New network:")
    show(net)
    if not ask_yes_no("Save?", True):
        print("Nothing changed.")
        return

    backup = path + "." + datetime.datetime.now().strftime("%Y%m%d-%H%M%S") + ".bak"
    shutil.copy2(path, backup)
    config.setdefault("vendorScreenData", {})["network"] = net
    by_board["network"] = dict(net)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(config, f, indent=2, ensure_ascii=False)
        f.write("\n")

    print("Saved. Backup: %s" % backup)
    print("Open the project in the editor, compile and upload.")
    if net.get("wifi_password") or net.get("upload_password"):
        print("The passwords are stored in configuration.json and in the firmware:")
        print("keep this project out of public repositories.")


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        print("\nNothing changed.")
        sys.exit(1)
