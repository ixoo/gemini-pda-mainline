#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reload the Wi-Fi modules and open wlan0 before the driver's attach is done.

Usage (root, on the station): wifi-early-open.py DIR
DIR holds old/ and new/, each with mac.ko and mt6797-consys.ko. Arms, in order:
  control  old modules, iwd stopped, wlan0 raised as soon as it exists
  forced   new modules, the same, and a scan requested right after the up
  iwd      new modules, iwd already running, nothing forced
It stops at the first failure and always puts the old modules back, with the
radios and daemons that were running. One JSON line per step, with no address or
network name.
"""
import errno, json, os, re, shutil, socket, struct, subprocess, sys, time

MODDIR = f"/lib/modules/{os.uname().release}"
FILES = ("mac.ko", "mt6797-consys.ko")
UNLOAD = ("mac", "btmt6797", "gnss-mt6797", "radio-mt6797", "mt6797-consys",
          "mt6797-wlan-core")
UNITS = ("iwd", "bluetooth", "gnss-mt6797")
ARMS = ["control"] * 2 + ["forced"] * 3 + ["iwd"] * 4
BAD = re.compile(r"WARNING:|BUG:|Oops|Call trace:|regulatory submission stopped|firmware stopped"
                 r"|blocked for more than")
KEEP = {
    "attach_line": re.compile(r"WLAN attach done with the interface up: (.*)"),
    "scan": re.compile(r"passive WLAN scan: (status=.*)"),
    "admitted": re.compile(r"passive WLAN scan: (admitted=1.*)"),
    "scan_refused": re.compile(r"passive WLAN submission stopped: (.*)"),
    "early_up": re.compile(r"wifi-early-open: (.*)"),
    "restart": re.compile(r"WLAN restart: (.*)"),
    "associated": re.compile(r"wlan0: (associated)$"),
    "ready": re.compile(r"TX status: (snapshot=2 status=\S+)"),
    "record": re.compile(r"private record prepare: (status=\S+)"),
}


class Stop(Exception):
    pass


def log(**kw):
    print(json.dumps({"t": round(time.monotonic(), 3), **kw}), flush=True)


def sh(*cmd, check=False):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if check and r.returncode:
        raise Stop(f"{cmd[0]} {cmd[-1]} exit {r.returncode}")
    return r.returncode


def read(path):
    with open(path) as f:
        return f.read().strip()


def loaded(m):
    return os.path.isdir("/sys/module/" + m.replace("-", "_"))


class Kmsg:
    def __init__(self):
        self.fd = os.open("/dev/kmsg", os.O_RDONLY | os.O_NONBLOCK)
        self.mark()

    def mark(self):
        os.lseek(self.fd, 0, os.SEEK_END)
        self.seen = {k: [] for k in KEEP}
        self.bad = []

    def poll(self):
        while True:
            try:
                rec = os.read(self.fd, 8192).decode(errors="replace")
            except BlockingIOError:
                return
            except BrokenPipeError:
                continue
            head, _, text = rec.partition(";")
            text = text.split("\n")[0]
            at = int(head.split(",")[2]) / 1e6
            for k, rx in KEEP.items():
                m = rx.search(text)
                if m:
                    self.seen[k].append([round(at, 4), m.group(1)])
            if BAD.search(text):
                self.bad.append(re.sub(r"([0-9a-f]{2}:){5}[0-9a-f]{2}", "<mac>", text)[:160])

    def wait(self, key, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.poll()
            if self.seen[key]:
                return True
            time.sleep(0.05)
        return False


def unload():
    for m in UNLOAD:
        for _ in range(10):
            if not loaded(m) or sh("modprobe", "-r", m) == 0:
                break
            time.sleep(1)
        if loaded(m):
            raise Stop(f"{m} still loaded")


def install(src):
    for f in FILES:
        shutil.copyfile(os.path.join(src, f), os.path.join(MODDIR, f))


def load():
    """Started, not waited for: the attach can run inside the last modprobe."""
    return subprocess.Popen(["sh", "-c", "for m in mt6797-wlan-core mt6797-consys mac; do "
                                         "modprobe $m || exit 1; done"])


def attr(kind, data):
    return struct.pack("=HH", 4 + len(data), kind) + data + b"\0" * (-len(data) % 4)


class Nl80211:
    def __init__(self):
        self.s = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, 16)
        self.s.bind((0, 0))
        self.s.settimeout(5)
        reply = self.call(16, 3, attr(2, b"nl80211\0"), ack=False)
        pos = 20
        while pos < len(reply):
            n, kind = struct.unpack_from("=HH", reply, pos)
            if kind == 1:
                self.family = struct.unpack_from("=H", reply, pos + 4)[0]
            pos += (n + 3) & ~3

    def call(self, family, cmd, attrs, ack=True):
        body = struct.pack("=BBH", cmd, 1, 0) + attrs
        flags = 5 if ack else 1
        self.s.send(struct.pack("=IHHII", 16 + len(body), family, flags, 1, 0) + body)
        data = self.s.recv(65536)
        if struct.unpack_from("=H", data, 4)[0] == 2:
            return -struct.unpack_from("=i", data, 16)[0]
        return data

    def link_up(self, ifindex):
        body = struct.pack("=BxHiII", 0, 0, ifindex, 1, 1)
        self.s.send(struct.pack("=IHHII", 16 + len(body), 16, 5, 1, 0) + body)
        return -struct.unpack_from("=i", self.s.recv(65536), 16)[0]

    def scan(self, ifindex):
        return self.call(self.family, 33, attr(3, struct.pack("=I", ifindex)))


def early_up(nl, scan):
    """Raise wlan0 the moment it exists; retry a refusal, which iwd would not.

    By index over rtnetlink, after watching sysfs: an ioctl by name makes the
    kernel try to load a module each time the name is missing, which costs
    more than the window lasts.
    """
    route = Nl80211.__new__(Nl80211)
    route.s = socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, 0)
    route.s.settimeout(5)
    path = "/sys/class/net/wlan0/ifindex"
    end = time.monotonic() + 15
    os.sched_setscheduler(0, os.SCHED_FIFO, os.sched_param(10))
    try:
        while True:
            try:
                with open(path) as f:
                    idx = int(f.read())
                break
            except (OSError, ValueError):
                if time.monotonic() > end:
                    raise Stop("no wlan0 in 15 s")
        seen = time.monotonic()
        refused = {}
        while True:
            err = route.link_up(idx)
            if not err:
                break
            key = errno.errorcode.get(err, str(err))
            refused[key] = refused.get(key, 0) + 1
            if time.monotonic() > seen + 5:
                return {"refused": refused, "up": False}
        up = time.monotonic()
        out = {"refused": refused, "up": True, "up_ms": round(1000 * (up - seen), 2)}
        if scan:
            err = nl.scan(idx)
            out["scan_errno"] = errno.errorcode.get(err, err)
            out["scan_ms"] = round(1000 * (time.monotonic() - up), 2)
    finally:
        os.sched_setscheduler(0, os.SCHED_OTHER, os.sched_param(0))
    # Place the up on the kernel log's clock, which is not CLOCK_MONOTONIC.
    with open("/dev/kmsg", "w") as f:
        f.write(f"wifi-early-open: up {1000 * (time.monotonic() - up):.2f} ms before this line, "
                f"seen {1000 * (up - seen):.2f} ms before the up")
    return out


def check(kmsg):
    kmsg.poll()
    if kmsg.bad:
        raise Stop(f"kernel: {kmsg.bad[:3]}")
    if read("/proc/sys/kernel/tainted") != "0":
        raise Stop("taint")
    if int(read("/sys/class/power_supply/battery/capacity")) < 30:
        raise Stop("battery")


def step(n, arm, kmsg, nl, base):
    # A D-Bus client starts a stopped iwd again, so mask it while it must be out.
    if arm != "iwd":
        sh("systemctl", "mask", "--runtime", "iwd", check=True)
    sh("systemctl", "stop", "iwd", check=True)
    unload()
    install(os.path.join(base, "old" if arm == "control" else "new"))
    if arm == "iwd":
        sh("systemctl", "start", "iwd", check=True)
        time.sleep(2)
    kmsg.mark()
    loading = load()
    out = {} if arm == "iwd" else early_up(nl, scan=True)
    if loading.wait(30):
        raise Stop("modprobe failed")
    if arm != "iwd":
        kmsg.wait("scan", 12)
        sh("systemctl", "unmask", "--runtime", "iwd", check=True)
        sh("systemctl", "start", "iwd", check=True)
    joined = kmsg.wait("associated", 60)
    time.sleep(5)
    kmsg.poll()
    up = read("/sys/class/net/wlan0/operstate") if os.path.exists("/sys/class/net/wlan0") else "gone"
    log(step=n, arm=arm, joined=joined, operstate=up, **out, kernel=kmsg.seen, bad=kmsg.bad)
    check(kmsg)
    if not joined or up != "up":
        raise Stop("no join")
    if arm == "forced" and (not out["up"] or out["refused"] or out["scan_errno"] != 0
                            or not kmsg.seen["scan"]):
        raise Stop("early open or scan refused")


def restore(base, had, units):
    sh("systemctl", "unmask", "--runtime", "iwd")
    sh("systemctl", "stop", "iwd")
    unload()
    install(os.path.join(base, "old"))
    ok = {"wifi-start": sh("/usr/lib/gemini/wifi-start")}
    if "btmt6797" in had:
        ok["bluetooth"] = sh("/usr/lib/gemini/hw-load", "bluetooth")
    if "radio-mt6797" in had:
        ok["fm"] = sh("/usr/lib/gemini/hw-load", "fm")
    if "gnss-mt6797" in had:
        ok["gnss"] = sh("modprobe", "gnss-mt6797")
    for u in units:
        ok[u] = sh("systemctl", "start", u)
    return ok


def main():
    base = sys.argv[1]
    kmsg, nl = Kmsg(), Nl80211()
    had = [m for m in UNLOAD if loaded(m)]
    units = [u for u in UNITS if sh("systemctl", "-q", "is-active", u) == 0]
    log(start=True, boot=read("/proc/sys/kernel/random/boot_id")[:8], had=had, units=units)
    why = "done"
    try:
        check(kmsg)
        for u in units:
            sh("systemctl", "stop", u, check=True)
        for n, arm in enumerate(ARMS, 1):
            step(n, arm, kmsg, nl, base)
    except Stop as e:
        why = str(e)
    except Exception as e:  # any surprise ends the run through the restore
        why = f"unexpected {type(e).__name__}: {e}"
    log(stop=why)
    try:
        kmsg.mark()
        ok = restore(base, had, units)
        joined = kmsg.wait("associated", 60)
        log(restored=ok, joined=joined, taint=read("/proc/sys/kernel/tainted"), bad=kmsg.bad)
    except Stop as e:
        log(restore_failed=str(e))


if __name__ == "__main__":
    main()
