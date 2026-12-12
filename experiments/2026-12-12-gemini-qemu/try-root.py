#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Boots a boot2 image with an Arch root in the emulated Gemini and checks the desktop.

usage: try-root.py BOOT_IMAGE ROOT_IMAGE OUTPUT_DIR [--first-boot PREPARED] [--no-gpu]
                   [--metal] [--shell]

ROOT_IMAGE is never written: the guest gets an overlay in OUTPUT_DIR, deleted afterwards.
Neither image is changed for this. Everything is typed on the emulated keyboard.

--first-boot PREPARED answers the first-boot questions of a fresh card (user "test",
password "gemini", no Wi-Fi country), then keeps the result as PREPARED, an overlay of
ROOT_IMAGE to pass as ROOT_IMAGE later. Without it, ROOT_IMAGE must be prepared.
--no-gpu leaves the Mali out, so Panfrost has nothing to drive.
--metal draws the Mali's large jobs with this Mac's GPU: faster, and not bit for bit the same.
--shell leaves the machine running, with a root shell on OUTPUT_DIR/serial.sock, and port
2222 of this host forwarded over the gadget's USB network to its SSH port. The stock root
masks its SSH server: "systemctl unmask sshd; systemctl start sshd" there starts it.

OUTPUT_DIR gets serial.log, desktop.png, dmesg.txt and unmodelled.log. Exits 0 if the
desktop is drawn and the guest reports nothing that expected.txt does not list."""
import hashlib
import pathlib
import re
import subprocess
import sys
import time

from dmesg import Qmp

HERE = pathlib.Path(__file__).resolve().parent
QEMU = HERE.parent.parent / "artifacts/qemu/build/qemu-system-aarch64"
PASSWORD = "gemini"     # of the throwaway user, in a root made for this
# Symbols as the Gemini US layout types them. Fn is the left Meta key.
SYMBOLS = {"\n": "ret", " ": "spc", ",": "comma", ".": "dot", "/": "shift-comma",
           "-": "meta_l-o", "_": "meta_l-j", "=": "meta_l-p", ">": "meta_l-6",
           "<": "meta_l-5", "&": "shift-7", ";": "meta_l-k", "'": "meta_l-m"}


class Machine:
    def __init__(self, boot, disks, out, gpu, port):
        self.out = out
        args = [QEMU, "-M", f"gemini-pda,{gpu}", "-nodefaults",
                "-display", "none",
                "-chardev", f"socket,id=uart,path={out}/serial.sock,server=on,wait=off,"
                f"logfile={out}/serial.log", "-serial", "chardev:uart",
                "-qmp", f"unix:{out}/qmp.sock,server=on,wait=off",
                "-nic", "user,net=10.15.19.0/24,host=10.15.19.1"
                + (f",hostfwd=tcp:127.0.0.1:{port}-10.15.19.82:22" if port else ""),
                "-d", "unimp,guest_errors", "-D", f"{out}/unmodelled.log", "-kernel", boot]
        for index, (kind, path) in enumerate(disks):
            args += ["-drive", f"if=sd,index={index},format={kind},file={path}"]
        self.process = subprocess.Popen(args)
        for _ in range(100):
            if (out / "qmp.sock").exists():
                break
            time.sleep(0.1)
        self.qmp = Qmp(f"{out}/qmp.sock")

    def key(self, chord):
        self.qmp.run("human-monitor-command", **{"command-line": f"sendkey {chord} 120"})
        time.sleep(0.25)

    def type(self, text):
        for c in text:
            self.key(SYMBOLS.get(c) or (f"shift-{c.lower()}" if c.isupper() else c))

    def screen(self):
        """The panel's pixels, three bytes each."""
        path = self.out / "screen.ppm"
        self.qmp.run("screendump", filename=str(path))
        data = path.read_bytes()
        path.unlink()
        return data.split(b"\n255\n", 1)[1]

    def wait_still(self, seconds, limit):
        """Waits until the screen shows nothing new, apart from a blinking cursor."""
        seen, since, end = [], time.time(), time.time() + limit
        while time.time() - since < seconds:
            if time.time() > end:
                raise SystemExit("the screen does not settle")
            now = hashlib.sha256(self.screen()).digest()
            if now not in seen:
                since = time.time()
            seen = [*seen, now][-4:]
            time.sleep(1)

    def wait_desktop(self, limit):
        """Waits for a wallpaper: a text console has a handful of colours."""
        end = time.time() + limit
        while time.time() < end and self.process.poll() is None:
            data = self.screen()
            if len({data[i:i + 3] for i in range(0, len(data), 33)}) > 500:
                time.sleep(20)                      # the panels draw after it
                return True
            time.sleep(3)
        return False

    def serial(self):
        return (self.out / "serial.log").read_text(errors="replace").replace("\r", "")

    def wait_serial(self, pattern, limit):
        end = time.time() + limit
        while not re.search(pattern, self.serial(), re.M):
            if time.time() > end or self.process.poll() is not None:
                raise SystemExit(f"no {pattern!r} on the serial port")
            time.sleep(1)


def first_boot(m):
    m.wait_still(25, 400)
    for answer in ("", "UTC", "", "test", PASSWORD, PASSWORD, ""):
        m.type(answer + "\n")
        m.wait_still(8, 400)


def guest_check(m, desktop, shell):
    """Runs guest/check from a text console. Returns the lines it reports."""
    if desktop:
        m.key("esc")                                # the first session's key overview
        time.sleep(3)
    m.key("ctrl-alt-tab" if desktop else "ctrl-alt-2")
    command = ("sudo mount -o ro /dev/mmcblk0p1 /mnt; sudo sh /mnt/check"
               + (" shell" if shell else ""))
    for attempt in range(3):                        # now and then a key gets lost
        if attempt:
            m.key("ctrl-c")                         # three wrong passwords lock the user out
            time.sleep(3)
        for text in ("", "test", PASSWORD, command, PASSWORD):
            m.type(text + "\n")
            time.sleep(8)
        if "check: begin" in m.serial():
            break
    m.wait_serial("^check: end", 120)
    report, log = m.serial().split("check: begin ", 1)[1].split("check: dmesg\n", 1)
    (m.out / "dmesg.txt").write_text(log.split("check: end\n", 1)[0])
    return report.splitlines()


def option(args, name):
    if name in args:
        args.remove(name)
        return True
    return False


def main():
    args = sys.argv[1:]
    shell = option(args, "--shell")
    gpu = "gpu=off" if option(args, "--no-gpu") else "gpu=on"
    if option(args, "--metal"):
        gpu += ",metal=on"
    prepared = None
    if "--first-boot" in args:
        at = args.index("--first-boot")
        prepared = pathlib.Path(args[at + 1])
        del args[at:at + 2]
    if len(args) != 3:
        sys.exit(__doc__)
    boot, root, out = args[0], pathlib.Path(args[1]).resolve(), pathlib.Path(args[2]).resolve()
    out.mkdir()
    emmc, overlay = out / "emmc.img", prepared or out / "root.qcow2"
    subprocess.run([HERE / "emmc.py", emmc, HERE / "guest"], check=True)
    kind = "qcow2" if root.suffix == ".qcow2" else "raw"
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-b", root, "-F", kind, overlay],
                   check=True)
    expected = [re.compile(line) for line in (HERE / "expected.txt").read_text().splitlines()
                if line and not line.startswith("#")]
    m = Machine(boot, [("raw", emmc), ("qcow2", overlay)], out, gpu,
                2222 if shell else None)
    wrong = []
    try:
        if prepared:
            first_boot(m)
        desktop = m.wait_desktop(400)
        m.qmp.run("screendump", filename=str(out / "desktop.png"), format="png")
        if not desktop:
            wrong.append("the desktop was not drawn")
        begin, *report = guest_check(m, desktop, shell)
        print("booted", begin)
        wrong += [line for line in report if not any(e.fullmatch(line) for e in expected)]
        if shell:
            print(f"running as process {m.process.pid}, root shell on {out}/serial.sock")
        else:
            m.type("sudo poweroff\n")
            try:
                m.process.wait(120)
            except subprocess.TimeoutExpired:
                wrong.append("it did not power off")
            end = m.serial().split("reboot: Power down\n", 1)
            wrong += end[1].splitlines() if len(end) == 2 else ["no orderly power-off"]
    finally:
        if m.process.poll() is None:
            m.qmp.run("screendump", filename=str(out / "last.png"), format="png")
        if not shell:
            m.process.kill()
            m.process.wait()
            emmc.unlink()
            if not prepared:
                overlay.unlink()
    for line in wrong:
        print("unexpected:", line)
    print("FAIL" if wrong else "PASS")
    sys.exit(bool(wrong))


if __name__ == "__main__":
    main()
