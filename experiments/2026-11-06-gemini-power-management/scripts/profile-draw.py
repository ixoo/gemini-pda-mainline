#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Screen-on draw and speed of the CPU profiles (see ../README.md, "CPU profiles").

  profile-draw.py run --clip FILE [--arms ABCDDCBA] [--loads idle,video,bursts]
                         [--seconds 300] [--settle 60]
  profile-draw.py report LOG

Root only, on the card root, with the cable out and the desktop on screen. For each arm it
sets the CPUs through cpu-profile, then measures three loads: the lit desktop left alone, a
looped video, and a fixed burst of hashing every 5 s. It holds the screen on and sleep off.
However it ends it sets the balanced profile and gives the idle behaviour back. It reads the
temperature, voltage and screen state every 30 s inside a window and never logs a user or
network name.
"""
import argparse
import concurrent.futures
import glob
import hashlib
import json
import os
import pwd
import re
import signal
import socket
import statistics
import subprocess
import sys
import time

BATTERY = '/sys/class/power_supply/battery/'
CPU = '/sys/devices/system/cpu/'
DPMS = '/sys/class/drm/card0-DSI-1/dpms'
BRIGHTNESS = '/sys/class/backlight/backlight/brightness'
BAD = re.compile(r'WARNING:|Oops|Internal error|Call trace')
ARMS = {'A': ['balanced'], 'B': ['try', '3', '0', '0'],
        'C': ['try', '7', '897000', '1209000'], 'D': ['try', '3', '897000', '0']}
ONLINE = {'A': '0-7', 'B': '0-3', 'C': '0-7', 'D': '0-3'}
LL_KHZ = {'A': '1547000', 'B': '1547000', 'C': '897000', 'D': '897000'}
LOADS = ('idle', 'video', 'bursts')
TICK = 30
BURST_EVERY = 5


class Stop(Exception):
    """The run ends here; the text says why."""


def read(path):
    with open(path) as f:
        return f.read().strip()


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True, check=False)


def temperature():
    return max(int(read(p)) for p in glob.glob('/sys/class/thermal/thermal_zone*/temp')
               if 'soc' in read(os.path.dirname(p) + '/type') or
               'cpu' in read(os.path.dirname(p) + '/type')) / 1000


def rates():
    """Time at each rate, per A53 cluster, in 10 ms units."""
    out = {}
    for policy in ('policy0', 'policy4'):
        try:
            lines = read(f'{CPU}cpufreq/{policy}/stats/time_in_state').splitlines()
            out[policy] = {k: int(v) for k, v in (line.split() for line in lines)}
        except OSError:  # the cluster is offline
            pass
    return out


def busy():
    """CPU time in use so far, all CPUs, in seconds."""
    v = [int(x) for x in read('/proc/stat').splitlines()[0].split()[1:9]]
    return (sum(v) - v[3] - v[4]) / os.sysconf('SC_CLK_TCK')


class Session:
    """Commands in the desktop session, as its user."""

    def __init__(self):
        pid = run('pgrep', '-x', 'noctalia').stdout.split()
        if not pid:
            raise Stop('no desktop session')
        self.user = pwd.getpwuid(os.stat('/proc/' + pid[0]).st_uid)
        with open(f'/proc/{pid[0]}/environ', 'rb') as f:
            env = dict(v.split(b'=', 1) for v in f.read().split(b'\0') if b'=' in v)
        self.env = {k.decode(): v.decode() for k, v in env.items()}

    def start(self, *cmd):
        return subprocess.Popen(cmd, env=self.env, user=self.user.pw_uid, group=self.user.pw_gid,
                                extra_groups=os.getgrouplist(self.user.pw_name, self.user.pw_gid),
                                cwd='/', stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)

    def caffeine(self, state):
        if self.start('noctalia', 'msg', 'caffeine-' + state).wait(timeout=20):
            raise Stop('caffeine-' + state + ' was refused')


class Video:
    def __init__(self, session, clip, seconds):
        self.path = session.env['XDG_RUNTIME_DIR'] + '/profile-draw.sock'
        self.proc = session.start('mpv', '--hwdec=vaapi', '--fs', '--loop-file=inf', '--no-audio',
                                  '--input-ipc-server=' + self.path, clip)
        time.sleep(8)
        try:
            if self.get('hwdec-current') != 'vaapi':
                raise Stop('the video is not decoded in hardware')
            # mpv's drop counters start again at 0 when the file loops.
            if self.get('duration') < seconds + 20:
                raise Stop('the clip is shorter than a window')
        except Stop:
            self.stop()
            raise

    def get(self, name):
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(10)
            try:
                s.connect(self.path)
                s.sendall(json.dumps({'command': ['get_property', name]}).encode() + b'\n')
                for line in s.makefile():
                    reply = json.loads(line)
                    if 'error' in reply:
                        return reply.get('data')
            except OSError as e:
                raise Stop('mpv does not answer') from e
        raise Stop('mpv does not answer')

    def drops(self):
        return (self.get('frame-drop-count') or 0) + (self.get('decoder-frame-drop-count') or 0)

    def stop(self):
        self.proc.terminate()
        self.proc.wait(timeout=20)


class Draw:
    def __init__(self, args):
        self.args = args
        self.log = open(args.log, 'a', buffering=1)
        self.session = Session()
        self.video = None
        self.taint = read('/proc/sys/kernel/tainted')
        self.brightness = read(BRIGHTNESS)
        self.block = bytes(4 << 20)
        self.pool = concurrent.futures.ThreadPoolExecutor(4)

    def say(self, what, **values):
        self.log.write(json.dumps({'time': time.strftime('%F %T %Z'), 'what': what, **values}) + '\n')

    def guard(self):
        """The cheap checks, also made inside a window."""
        if read(BATTERY + 'status') != 'Discharging':
            raise Stop('the charger is attached')
        if read(DPMS) != 'On':
            raise Stop('the screen went off')
        if temperature() >= 80:
            raise Stop('80 C reached')

    def check(self, arm):
        self.guard()
        if int(read(BATTERY + 'capacity')) < self.args.floor_pct:
            raise Stop('battery low')
        if read('/proc/sys/kernel/tainted') != self.taint:
            raise Stop('the kernel became tainted')
        if read(BRIGHTNESS) != self.brightness:
            raise Stop('the brightness changed')
        if read(CPU + 'online') != ONLINE[arm]:
            raise Stop('CPUs online: ' + read(CPU + 'online'))
        if read(CPU + 'cpufreq/policy0/scaling_max_freq') != LL_KHZ[arm]:
            raise Stop('the LL cap is ' + read(CPU + 'cpufreq/policy0/scaling_max_freq'))
        if any(BAD.search(s) for s in run('dmesg').stdout.splitlines()[self.seen:]):
            raise Stop('a kernel warning')

    def hash(self, _):
        h = hashlib.sha256()
        for _ in range(self.args.blocks):
            h.update(self.block)
        return h.hexdigest()

    def burst(self):
        begin = time.monotonic()
        if len(set(self.pool.map(self.hash, range(4)))) != 1:
            raise Stop('the hashes differ')
        return time.monotonic() - begin

    def window(self, number, arm, load):
        if load == 'video':
            self.video = Video(self.session, self.args.clip, self.args.seconds + self.args.lead)
        time.sleep(self.args.lead)
        self.check(arm)
        drops = self.video.drops() if self.video else 0
        before, used = rates(), busy()
        volts, temps, bursts = [], [], []
        charge, begin = int(read(BATTERY + 'charge_now')), time.monotonic()
        end, tick, next_burst = begin + self.args.seconds, begin, begin
        while time.monotonic() < end:
            now = time.monotonic()
            if now >= tick:
                self.guard()
                volts.append(int(read(BATTERY + 'voltage_now')))
                temps.append(temperature())
                tick += TICK
            if load == 'bursts' and now >= next_burst:
                bursts.append(self.burst())
                next_burst += BURST_EVERY
                # A burst that overran its slot skips to the next one.
                while next_burst < time.monotonic():
                    next_burst += BURST_EVERY
            wake = min(tick, end, next_burst if load == 'bursts' else end)
            time.sleep(max(0, wake - time.monotonic()))
        charge -= int(read(BATTERY + 'charge_now'))
        took = time.monotonic() - begin
        used = busy() - used
        after = rates()
        out = {'number': number, 'arm': arm, 'load': load, 'seconds': round(took, 1),
               'fall_uah': charge, 'ma': round(charge * 3.6 / took, 2),
               'mv': round(statistics.mean(volts) / 1000), 'c_max': max(temps),
               'cpu_s': round(used, 1),
               'ticks': {p: {k: n - before[p].get(k, 0) for k, n in s.items()
                             if n != before[p].get(k, 0)}
                         for p, s in after.items() if p in before}}
        if self.video:
            out['dropped'] = self.video.drops() - drops
            self.video.stop()
            self.video = None
        if bursts:
            out.update(bursts=len(bursts), burst_s=round(statistics.median(bursts), 3),
                       burst_max_s=round(max(bursts), 3))
        self.say('window', **out)
        self.check(arm)

    def profile(self, words):
        r = run(self.args.cpu_profile, *words)
        if r.returncode:
            raise Stop('cpu-profile: ' + r.stderr.strip())

    def run(self):
        self.seen = len(run('dmesg').stdout.splitlines())
        self.session.caffeine('enable')
        self.say('start', boot=read('/proc/sys/kernel/random/boot_id')[:8], arms=self.args.arms,
                 seconds=self.args.seconds, blocks=self.args.blocks, brightness=self.brightness,
                 cap=int(read(BATTERY + 'capacity')), taint=self.taint)
        for number, arm in enumerate(self.args.arms, 1):
            self.guard()
            self.profile(ARMS[arm])
            time.sleep(self.args.settle)
            for load in self.args.loads.split(','):
                self.window(number, arm, load)

    def restore(self):
        if self.video:
            self.video.stop()
        for step in (lambda: self.profile(['balanced']),
                     lambda: self.session.caffeine('disable')):
            try:
                step()
            except (OSError, Stop, subprocess.SubprocessError) as e:
                self.say('restore failed', error=str(e))
        self.say('restored', online=read(CPU + 'online'),
                 max_khz=[read(f'{CPU}cpufreq/{p}/scaling_max_freq') for p in ('policy0', 'policy4')],
                 cap=int(read(BATTERY + 'capacity')), taint=read('/proc/sys/kernel/tainted'))


def report(path):
    with open(path) as f:
        rows = [r for r in map(json.loads, f) if r['what'] == 'window']
    for load in LOADS:
        print(load)
        base = [r['ma'] for r in rows if r['load'] == load and r['arm'] == 'A']
        for arm in ARMS:
            these = [r for r in rows if r['load'] == load and r['arm'] == arm]
            if not these or not base:
                continue
            ma = [r['ma'] for r in these]
            saved = statistics.mean(base) - statistics.mean(ma)
            extra = {'idle': '', 'video': f" dropped {[r.get('dropped') for r in these]}",
                     'bursts': f" burst {[r.get('burst_s') for r in these]} s"}[load]
            print(f'  {arm} {ma} mA, mean {statistics.mean(ma):.1f}, saves {saved:.1f}, '
                  f'spread {max(ma) - min(ma):.1f},{extra} cpu {[r["cpu_s"] for r in these]} s')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest='mode', required=True)
    p = sub.add_parser('run')
    p.add_argument('--clip', required=True)
    p.add_argument('--arms', default='ABCDDCBA')
    p.add_argument('--loads', default=','.join(LOADS))
    p.add_argument('--seconds', type=int, default=300)
    p.add_argument('--settle', type=int, default=60, help='after an arm is set')
    p.add_argument('--lead', type=int, default=15, help='before each window')
    p.add_argument('--blocks', type=int, default=100, help='4 MiB blocks per thread per burst')
    p.add_argument('--floor-pct', type=int, default=30, help='stop below this battery level')
    p.add_argument('--cpu-profile', default='/var/tmp/cpu-profile')
    p.add_argument('--log', default='/var/tmp/profile-draw.log')
    sub.add_parser('report').add_argument('log')
    args = parser.parse_args()
    if args.mode == 'report':
        report(args.log)
        return 0

    def stopped(*_):
        raise Stop('asked to stop')
    signal.signal(signal.SIGTERM, stopped)
    signal.signal(signal.SIGINT, stopped)
    draw = Draw(args)
    try:
        draw.run()
        return 0
    except Exception as e:  # any surprise ends the run, with its reason in the log
        draw.say('stop', reason=str(e) if isinstance(e, Stop) else repr(e))
        return 1
    finally:
        draw.restore()


if __name__ == '__main__':
    sys.exit(main())
