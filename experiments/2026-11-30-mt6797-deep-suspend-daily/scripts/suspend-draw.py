#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Suspend draw with and without the A53 floor, on the card root (see ../README.md).

  suspend-draw.py run    base and floor windows in turn, starting and ending with base
  suspend-draw.py boot   read-only check of SODI, the suspend default and Wi-Fi after a boot

Root only. "run" wants the cable out. Each window waits for the session's own idle path
(screen off, CPUs 1-7 offline, SODI), suspends for --seconds on the SPM timer, and reads the
gauge from the kernel's line at entry and again at the first moment after the wake. It
checks that Wi-Fi comes back after each one. It writes only the spm-sleep timer parameters
and the A53 and CCI frequency limits, and restores them however it ends. It never logs a
network name. Any key press ends it.
"""
import argparse
import glob
import json
import re
import signal
import subprocess
import sys
import time

SPM = '/sys/module/mt6797_spm_sleep/parameters/'
BATTERY = '/sys/class/power_supply/battery/'
CPU = '/sys/devices/system/cpu/'
SODI = CPU + 'cpu0/cpuidle/state1/'
CCI = '/sys/class/devfreq/cci/'
DPMS = '/sys/class/drm/card0-DSI-1/dpms'
BAD = re.compile(r'WARNING:|Oops|Internal error|Call trace|failed to suspend|did not drain')


class Stop(Exception):
    """The run ends here; the text says why."""


def read(path):
    with open(path) as f:
        return f.read().strip()


def write(path, value):
    with open(path, 'w') as f:
        f.write(str(value))


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True, check=False).stdout


def slept():
    """Seconds this boot has spent suspended."""
    return time.clock_gettime(time.CLOCK_BOOTTIME) - time.clock_gettime(time.CLOCK_MONOTONIC)


def kernel(since=0.0):
    """Kernel log lines after a kernel timestamp, as (timestamp, text)."""
    out = []
    for line in run('dmesg').splitlines():
        m = re.match(r'\[\s*(\d+\.\d+)\] (.*)', line)
        if m and float(m[1]) > since:
            out.append((float(m[1]), m[2]))
    return out


def rails():
    out = {}
    for d in glob.glob('/sys/class/regulator/regulator.*'):
        name = read(d + '/name')
        if name in ('vproc1', 'vsram_l'):
            out[name] = int(read(d + '/microvolts')) // 1000
    return out


def wait(what, seconds, check):
    end = time.monotonic() + seconds
    while not check():
        if time.monotonic() > end:
            raise Stop(f'{what}: not within {seconds} s')
        time.sleep(1)


def online(cpus):
    return [read(f'{CPU}cpu{n}/online') for n in cpus]


def wifi(since):
    """Wi-Fi after a start: joined, and iwd started after the phy registered."""
    phy = [t for t, s in kernel(since) if 'Selected rate control algorithm' in s]
    iwd = int(run('systemctl', 'show', 'iwd', '-p', 'ActiveEnterTimestampMonotonic',
                  '--value') or 0) / 1e6
    refused = 0
    for line in run('journalctl', '-b', '-u', 'iwd', '-o', 'json').splitlines():
        entry = json.loads(line)
        if int(entry['__MONOTONIC_TIMESTAMP']) / 1e6 > since:
            refused += 'operation not supported' in str(entry.get('MESSAGE', '')).lower()
    return {'joined': run('iw', 'dev', 'wlan0', 'link').startswith('Connected'),
            'iwd_after_phy_s': round(iwd - phy[-1], 2) if phy else None,
            'iwd_refused': refused}


class Draw:
    def __init__(self, args):
        self.args = args
        self.log = open(args.log, 'a', buffering=1)
        self.saved = {SPM + p: read(SPM + p)
                      for p in ('reserve_pct', 'timer_sec', 'timer_resleep')}
        self.limits = {}
        self.taint = read('/proc/sys/kernel/tainted')
        self.fail = read('/sys/power/suspend_stats/fail')

    def say(self, what, **values):
        self.log.write(json.dumps({'time': time.strftime('%F %T %Z'), 'what': what, **values}) + '\n')

    def guard(self, since):
        if read(BATTERY + 'status') != 'Discharging':
            raise Stop('the charger is attached')
        if int(read(BATTERY + 'capacity')) < self.args.floor_pct:
            raise Stop('battery low')
        if read('/proc/sys/kernel/tainted') != self.taint:
            raise Stop('the kernel became tainted')
        if read('/sys/power/suspend_stats/fail') != self.fail:
            raise Stop('a suspend failed')
        if any(BAD.search(s) for _, s in kernel(since)):
            raise Stop('a kernel warning')

    def cpus_back(self):
        run('/usr/lib/gemini/cpus-dark', 'on')
        wait('CPUs 1-7 online', 30, lambda: set(online(range(1, 8))) == {'1'})

    def cap(self):
        """Hold the A53s and the CCI at their lowest point. CPUs 1-7 must be online."""
        for policy in ('policy0', 'policy4'):
            path = f'{CPU}cpufreq/{policy}/'
            self.limits[path + 'scaling_max_freq'] = read(path + 'scaling_max_freq')
            write(path + 'scaling_max_freq', read(path + 'cpuinfo_min_freq'))
        self.limits[CCI + 'max_freq'] = read(CCI + 'max_freq')
        write(CCI + 'max_freq', read(CCI + 'min_freq'))

    def uncap(self):
        if not self.limits:
            return
        self.cpus_back()
        for path, value in self.limits.items():
            write(path, value)
        self.limits = {}

    def window(self, number, kind):
        mark = kernel()[-1][0]
        self.guard(mark)
        if kind == 'floor':
            self.cpus_back()
            self.cap()
        wait('screen off and CPUs 1-7 offline (the session may be in use)', 300,
             lambda: read(DPMS) == 'Off' and set(online(range(1, 8))) == {'0'})
        sodi = int(read(SODI + 'usage'))
        time.sleep(15)
        sodi = int(read(SODI + 'usage')) - sodi
        self.guard(mark)
        before = {'rails_mv': rails(), 'cci_khz': int(read(CCI + 'cur_freq')) // 1000,
                  'cap': int(read(BATTERY + 'capacity')), 'sodi_in_15s': sodi}

        mark, asleep = kernel()[-1][0], slept()
        # Not waited for: the script is frozen with everything else.
        request = subprocess.Popen(['systemctl', 'suspend'])
        end = time.monotonic() + 90
        while slept() - asleep < 1:
            if time.monotonic() > end:
                raise Stop('no suspend within 90 s of asking')
            time.sleep(0.05)
        charge = int(read(BATTERY + 'charge_now'))
        asleep = slept() - asleep
        request.wait(timeout=60)
        self.uncap()
        time.sleep(5)

        lines = kernel(mark)
        entry = [re.search(r'battery wake after (\d+) s \(charge (\d+) uAh\)', s) for _, s in lines]
        entry = [m for m in entry if m]
        wake = [s for _, s in lines if 'wake: returned=' in s]
        khz = [m[1] for m in (re.search(r'CPU0 at (\d+) kHz, cpu pdn 1', s) for _, s in lines) if m]
        if len(entry) != 1 or len(wake) != 1 or len(khz) != 1:
            raise Stop(f'expected one suspend with CPU0 powered down, found {len(entry)} entries, '
                       f'{len(wake)} wakes, {len(khz)} power-downs')
        fall = int(entry[0][2]) - charge
        self.say('window', number=number, kind=kind, asleep_s=round(asleep, 1), fall_uah=fall,
                 ma=round(fall * 3.6 / asleep, 2), cpu0_khz=int(khz[0]), **before)
        self.guard(mark)
        if 'returned=1 ' not in wake[0] or 'backstop=0 ' not in wake[0]:
            raise Stop('the suspend program did not return by itself')
        if not re.search(r'\br12=0*1 ', wake[0]):
            raise Stop('woken by something other than the timer')
        if int(entry[0][1]) != self.args.seconds:
            raise Stop(f'the timer was set for {entry[0][1]} s')

        try:
            wait('Wi-Fi', 90, lambda: wifi(mark)['joined'])
        finally:
            self.say('wifi', number=number, **wifi(mark))

        return fall * 3.6 / asleep

    def run(self):
        if read(SPM + 'sleep_cpu_pdn') != 'Y' or read(SODI + 'disable') != '0':
            raise Stop('wants sleep_cpu_pdn=Y and SODI enabled')
        # Near full, the battery estimate would be longer than the timer.
        if int(read(BATTERY + 'capacity')) > 97:
            raise Stop('wants the battery at 97 % or less')
        self.say('start', boot=read('/proc/sys/kernel/random/boot_id')[:8],
                 package=run('pacman', '-Q', 'gemini-base').strip(), taint=self.taint,
                 cap=int(read(BATTERY + 'capacity')), saved=list(self.saved.values()))
        self.guard(kernel()[-1][0])
        write(SPM + 'reserve_pct', 99)
        write(SPM + 'timer_sec', self.args.seconds)
        write(SPM + 'timer_resleep', 'N')
        kinds = ['base', 'floor'] * self.args.pairs + ['base']
        draws = [self.window(n, kind) for n, kind in enumerate(kinds, 1)]
        # Each floor window against the mean of the base windows on either side of it.
        saved = [round((draws[n - 1] + draws[n + 1]) / 2 - draws[n], 2)
                 for n in range(1, len(draws), 2)]
        self.say('result', floor_saves_ma=saved, mean=round(sum(saved) / len(saved), 2))

    def restore(self):
        for step in [self.uncap] + [lambda p=p, v=v: write(p, v) for p, v in self.saved.items()]:
            try:
                step()
            except (OSError, Stop) as e:
                self.say('restore failed', error=str(e))
        self.say('restored', spm=[read(p) for p in self.saved], taint=read('/proc/sys/kernel/tainted'))


def boot():
    """Read-only, after a boot."""
    print(json.dumps({
        'boot': read('/proc/sys/kernel/random/boot_id')[:8],
        'package': run('pacman', '-Q', 'gemini-base').strip(),
        'gemini_sodi': run('systemctl', 'is-active', 'gemini-sodi').strip(),
        'sodi_disabled': read(SODI + 'disable'),
        'sleep_cpu_pdn': read(SPM + 'sleep_cpu_pdn'),
        'taint': read('/proc/sys/kernel/tainted'),
        'failed_units': len(run('systemctl', '--failed', '--no-legend').splitlines()),
        'kernel_warnings': sum(bool(BAD.search(s)) for _, s in kernel()),
        'wifi': wifi(0.0)}, indent=1))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('mode', choices=('run', 'boot'))
    parser.add_argument('--pairs', type=int, default=3)
    parser.add_argument('--seconds', type=int, default=600, help='1 to 600')
    parser.add_argument('--floor-pct', type=int, default=30, help='stop below this battery level')
    parser.add_argument('--log', default='/var/tmp/suspend-draw.log')
    args = parser.parse_args()
    if args.mode == 'boot':
        boot()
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
