#!/usr/bin/env python3
"""Head-to-head macOS browser performance benchmark: myArc vs Helium vs Dia.

Measures on the same hardware with identical local pages, background launches
(open -g), and warmed-once profiles:
  - Cold launch -> window on screen (ms, median of 5 runs)
  - Settled Idle CPU (%) & Idle wakeups/s (1 tab, 10 tabs; 25s settle + 10s sample)
  - Memory phys_footprint (MiB via /usr/bin/footprint, 1 tab & 10 tabs)
"""
from pathlib import Path
import json
import os
import platform
import shutil
import statistics
import subprocess
import tempfile
import time

from apps import start_server

ROOT = Path(__file__).resolve().parents[2]
WAIT_SRC = Path(__file__).resolve().parent / 'wait_window.swift'
WAIT_BIN = Path('/tmp/myarc-bench-wait-window')

BROWSERS = [
    {
        'id': 'myarc',
        'name': 'myArc',
        'app': Path(os.environ.get('MYARC_APP', str(Path.home() / '.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app'))),
        'profile_style': 'chromium',
        'extra_args': ['--myarc-skip-onboarding', '--myarc-background-launch'],
    },
    {
        'id': 'chrome',
        'name': 'Chrome',
        'app': Path('/Applications/Google Chrome.app'),
        'profile_style': 'chromium',
        'extra_args': [],
    },
    {
        'id': 'ardia',
        'name': 'Ardia',
        'app': Path(os.environ.get('ARDIA_APP', '/Applications/Ardia.app')),
        'profile_style': 'ardia',
        'extra_args': ['--no-onboarding'],
    },
    {
        'id': 'zen',
        'name': 'Zen',
        'app': Path('/Applications/Zen.app'),
        'profile_style': 'gecko',
        'extra_args': ['-no-remote'],
    },
    {
        'id': 'helium',
        'name': 'Helium',
        'app': Path('/Applications/Helium.app'),
        'profile_style': 'chromium',
        'extra_args': [],
    },
    {
        'id': 'dia',
        'name': 'Dia',
        'app': Path('/Applications/Dia.app'),
        'profile_style': 'chromium',
        'extra_args': [],
    },
]


def ensure_wait_bin():
    if not WAIT_BIN.is_file() or WAIT_SRC.stat().st_mtime > WAIT_BIN.stat().st_mtime:
        subprocess.run(['swiftc', '-O', str(WAIT_SRC), '-o', str(WAIT_BIN)], check=True)


def app_version(app: Path) -> str:
    plist = app / 'Contents/Info.plist'
    try:
        return subprocess.check_output(
            ['/usr/libexec/PlistBuddy', '-c', 'Print :CFBundleShortVersionString', str(plist)],
            text=True,
        ).strip()
    except Exception:
        return 'unknown'


def process_tree_pids(root_pid: int) -> list[int]:
    out = subprocess.check_output(['ps', '-eo', 'pid=,ppid='], text=True)
    rows = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 2:
            rows.append((int(parts[0]), int(parts[1])))
    pids = {root_pid}
    changed = True
    while changed:
        changed = False
        for p, pp in rows:
            if pp in pids and p not in pids:
                pids.add(p)
                changed = True
    return sorted(pids)


def kill_tree(root_pid: int):
    pids = process_tree_pids(root_pid)
    for sig in ('-TERM', '-KILL'):
        for p in pids:
            subprocess.run(['kill', sig, str(p)], stderr=subprocess.DEVNULL)
        time.sleep(0.4)


def launch_bg(app: Path, profile: Path, urls: list[str], extra_args: list[str], profile_style: str = 'chromium') -> tuple[int, float]:
    if profile_style == 'gecko':
        args = [
            'open', '-g', '-n', '-a', str(app), '--args',
            '-profile', str(profile),
            *extra_args,
            *urls,
        ]
        grep_pat = str(profile)
    elif profile_style == 'ardia':
        args = [
            'open', '-g', '-n', '-a', str(app), '--args',
            '--data-dir', str(profile),
            *extra_args,
            *urls,
        ]
        grep_pat = str(profile)
    else:
        args = [
            'open', '-g', '-n', '-a', str(app), '--args',
            f'--user-data-dir={profile}',
            '--no-first-run',
            '--no-default-browser-check',
            *extra_args,
            *urls,
        ]
        grep_pat = f'--user-data-dir={profile}'
    t0 = time.perf_counter()
    subprocess.run(args, check=True)
    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        out = subprocess.run(
            ['pgrep', '-f', '--', grep_pat],
            capture_output=True,
            text=True,
        ).stdout.strip().splitlines()
        if out:
            return int(out[0]), t0
        time.sleep(0.01)
    raise RuntimeError(f'{app.name} did not start')


def measure_footprint_mib(root_pid: int) -> float:
    with tempfile.NamedTemporaryFile(suffix='.json', delete=False) as tmp:
        tmp_path = Path(tmp.name)
    try:
        for _ in range(3):
            pids = process_tree_pids(root_pid)
            if not pids:
                return 0.0
            cmd = ['/usr/bin/footprint', '-f', 'bytes', '-j', str(tmp_path)]
            for p in pids:
                cmd.extend(['-p', str(p)])
            subprocess.run(cmd, capture_output=True, text=True)
            raw = tmp_path.read_text().strip()
            if raw:
                data = json.loads(raw)
                total_bytes = sum(proc.get('footprint', 0) for proc in data.get('processes', []))
                if total_bytes > 0:
                    return round(total_bytes / (1024 * 1024), 1)
            time.sleep(0.3)
        return 0.0
    finally:
        tmp_path.unlink(missing_ok=True)


def measure_idle_top(pids: list[int], sample_s: int = 10) -> tuple[float, float]:
    pid_set = set(pids)
    out = subprocess.check_output(
        ['top', '-d', '-l', '2', '-s', str(sample_s), '-stats', 'pid,cpu,idlew'],
        text=True,
    )
    # Keep only the second sample (after the second "PID" header).
    blocks = out.split('PID ')
    last_block = blocks[-1] if len(blocks) >= 2 else out
    total_cpu = 0.0
    total_idlew = 0
    for line in last_block.splitlines()[1:]:
        parts = line.split()
        if len(parts) < 3 or not parts[0].isdigit():
            continue
        p = int(parts[0])
        if p in pid_set:
            try:
                total_cpu += float(parts[1])
                raw_w = parts[2].rstrip('+')
                total_idlew += int(raw_w)
            except ValueError:
                pass
    return round(total_cpu, 2), round(total_idlew / float(sample_s), 1)


def bench_browser(spec: dict, port: int, runs: int = 5) -> dict:
    app = spec['app']
    extra = spec['extra_args']
    style = spec.get('profile_style', 'chromium')
    profile = Path(tempfile.mkdtemp(prefix=f'myarc-cmp-{spec["id"]}-'))
    try:
        # Warm profile once so cold launch reflects real everyday startup.
        pid, _ = launch_bg(app, profile, ['about:blank'], extra, style)
        subprocess.run([str(WAIT_BIN), str(pid), '15000'], capture_output=True)
        time.sleep(2.5)
        kill_tree(pid)
        time.sleep(0.6)

        # 1. Cold launch -> window on screen (median of 5 runs)
        cold_samples = []
        for _ in range(runs):
            pid, t0 = launch_bg(app, profile, ['about:blank'], extra, style)
            res = subprocess.run([str(WAIT_BIN), str(pid), '15000'], capture_output=True, text=True)
            if res.returncode == 0:
                total_ms = (time.perf_counter() - t0) * 1000.0
                cold_samples.append(round(total_ms, 1))
            kill_tree(pid)
            time.sleep(0.5)

        # 2. 1 tab settled (25s settle + 10s top sample + footprint)
        base = f'http://127.0.0.1:{port}'
        pid, _ = launch_bg(app, profile, [f'{base}/form'], extra, style)
        subprocess.run([str(WAIT_BIN), str(pid), '15000'], capture_output=True)
        time.sleep(25.0)
        pids_1 = process_tree_pids(pid)
        cpu_1, wake_1 = measure_idle_top(pids_1, sample_s=10)
        mem_1 = measure_footprint_mib(pid)
        kill_tree(pid)
        time.sleep(0.6)

        # 3. 10 tabs settled (25s settle + 10s top sample + footprint)
        urls_10 = [f'{base}{["/form", "/table", "/modal", "/responsive"][i % 4]}?t={i}' for i in range(10)]
        pid, _ = launch_bg(app, profile, urls_10, extra, style)
        subprocess.run([str(WAIT_BIN), str(pid), '15000'], capture_output=True)
        time.sleep(25.0)
        pids_10 = process_tree_pids(pid)
        cpu_10, wake_10 = measure_idle_top(pids_10, sample_s=10)
        mem_10 = measure_footprint_mib(pid)
        kill_tree(pid)

        return {
            'id': spec['id'],
            'name': spec['name'],
            'version': app_version(app),
            'cold_launch_ms': round(statistics.median(cold_samples), 1) if cold_samples else None,
            'cold_samples_ms': cold_samples,
            'idle_1_tab': {'cpu_pct': cpu_1, 'wakeups_per_s': wake_1, 'memory_mib': mem_1},
            'idle_10_tabs': {'cpu_pct': cpu_10, 'wakeups_per_s': wake_10, 'memory_mib': mem_10},
        }
    finally:
        shutil.rmtree(profile, ignore_errors=True)


def main():
    ensure_wait_bin()
    only = {x.strip() for x in os.environ.get('ONLY', '').split(',') if x.strip()}
    out_path = Path(__file__).resolve().parent / 'browsers-macos.json'
    existing = {}
    if only and out_path.is_file():
        for b in json.loads(out_path.read_text()).get('browsers', []):
            existing[b['id']] = b

    server, port = start_server(0)
    try:
        for spec in BROWSERS:
            if only and spec['id'] not in only:
                continue
            if not spec['app'].exists():
                print(f'Skipping {spec["name"]} (not found at {spec["app"]})')
                continue
            print(f'Benchmarking {spec["name"]} ({spec["app"]})...', flush=True)
            row = bench_browser(spec, port)
            existing[spec['id']] = row
            print(json.dumps(row, indent=2), flush=True)
    finally:
        server.shutdown()

    order = [spec['id'] for spec in BROWSERS]
    results = [existing[i] for i in order if i in existing]
    payload = {
        'os': f'macOS {platform.mac_ver()[0]}',
        'arch': platform.machine(),
        'date': time.strftime('%Y-%m-%d'),
        'browsers': results,
    }
    out_path.write_text(json.dumps(payload, indent=2) + '\n')
    print(f'Wrote {out_path}')


if __name__ == '__main__':
    main()
