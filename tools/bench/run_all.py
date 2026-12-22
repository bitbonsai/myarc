#!/usr/bin/env python3
"""Reproducible myArc CLI/MCP token-efficiency and browser performance benchmark.

Runs against a real local myArc.app build in the background (open -g) with a
disposable profile and writes verified metrics to tools/bench/results-macos.json.
"""
from pathlib import Path
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

from apps import PAGES, start_server

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_APP = Path.home() / '.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app'
DEFAULT_CLI = ROOT / 'target/release/myarc'
BGCAP_SRC = ROOT / 'tools/bgcapture.swift'
BGCAP_BIN = Path('/tmp/myarc-bench-bgcapture')


def est_tokens(text_bytes: int) -> int:
    return max(1, round(text_bytes / 4))


def ensure_bgcapture():
    if not BGCAP_BIN.is_file():
        subprocess.run(['swiftc', '-O', str(BGCAP_SRC), '-o', str(BGCAP_BIN)], check=True)


def run_cli(cli: Path, args: list[str], env: dict[str, str]) -> tuple[int, str, str, float]:
    t0 = time.perf_counter()
    proc = subprocess.run(
        [str(cli), *args],
        env=env,
        capture_output=True,
        text=True,
        timeout=30,
    )
    elapsed_ms = (time.perf_counter() - t0) * 1000.0
    return proc.returncode, proc.stdout, proc.stderr, elapsed_ms


def hardware_info() -> dict:
    def _sysctl(key: str) -> str:
        try:
            return subprocess.check_output(['sysctl', '-n', key], text=True).strip()
        except Exception:
            return ''

    mem_bytes = _sysctl('hw.memsize')
    ram_gb = round(int(mem_bytes) / (1024 ** 3)) if mem_bytes.isdigit() else 0
    commit = subprocess.check_output(['git', 'rev-parse', '--short', 'HEAD'], cwd=ROOT, text=True).strip()
    return {
        'os': f'macOS {platform.mac_ver()[0]}',
        'arch': platform.machine(),
        'cpu': _sysctl('machdep.cpu.brand_string') or platform.processor(),
        'ram_gb': ram_gb,
        'commit': commit,
        'date': time.strftime('%Y-%m-%d'),
    }


def launch_bg_app(app: Path, profile: Path, ctrl_dir: Path | None = None, url: str = 'about:blank') -> int:
    env = os.environ.copy()
    args = [
        'open', '-g', '-n', '-a', str(app), '--args',
        f'--user-data-dir={profile}',
        '--no-first-run',
        '--no-default-browser-check',
        '--myarc-skip-onboarding',
        '--myarc-background-launch',
    ]
    if ctrl_dir is not None:
        env['MYARC_CONTROL_DIR'] = str(ctrl_dir)
        args.append('--myarc-enable-control')
    args.append(url)
    subprocess.run(args, env=env, check=True)

    deadline = time.monotonic() + 15.0
    while time.monotonic() < deadline:
        out = subprocess.run(
            ['pgrep', '-f', '--', f'--user-data-dir={profile}'],
            capture_output=True,
            text=True,
        ).stdout.strip().splitlines()
        if out:
            return int(out[0])
        time.sleep(0.05)
    raise RuntimeError('myArc process did not start')


def wait_for_window(pid: int, timeout: float = 15.0) -> float:
    t0 = time.perf_counter()
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        res = subprocess.run(
            [str(BGCAP_BIN), 'press', str(pid), 'dump'],
            capture_output=True,
            text=True,
        )
        if res.returncode == 0 and 'AXWindow' in res.stdout:
            return (time.perf_counter() - t0) * 1000.0
        time.sleep(0.05)
    return (time.perf_counter() - t0) * 1000.0


def kill_tree(pid: int):
    subprocess.run(['pkill', '-TERM', '-P', str(pid)], stderr=subprocess.DEVNULL)
    subprocess.run(['kill', '-TERM', str(pid)], stderr=subprocess.DEVNULL)
    time.sleep(0.5)
    subprocess.run(['pkill', '-KILL', '-P', str(pid)], stderr=subprocess.DEVNULL)
    subprocess.run(['kill', '-KILL', str(pid)], stderr=subprocess.DEVNULL)


def measure_cold_launch(app: Path, runs: int = 3) -> dict:
    samples = []
    for _ in range(runs):
        profile = Path(tempfile.mkdtemp(prefix='myarc-bench-cold-'))
        try:
            t0 = time.perf_counter()
            pid = launch_bg_app(app, profile)
            wait_for_window(pid)
            samples.append(round((time.perf_counter() - t0) * 1000.0, 1))
            kill_tree(pid)
        finally:
            shutil.rmtree(profile, ignore_errors=True)
            time.sleep(0.4)
    return {
        'runs': runs,
        'median_ms': round(statistics.median(samples), 1),
        'samples_ms': samples,
    }


def sample_process_tree(pid: int, duration_s: float = 5.0) -> dict:
    cpu_samples = []
    rss_mb_samples = []
    deadline = time.monotonic() + duration_s
    while time.monotonic() < deadline:
        ps_out = subprocess.check_output(
            ['ps', '-eo', 'pid=,ppid=,%cpu=,rss='], text=True
        )
        children = {pid}
        rows = []
        for line in ps_out.splitlines():
            parts = line.split()
            if len(parts) != 4:
                continue
            p, pp, cpu, rss = int(parts[0]), int(parts[1]), float(parts[2]), int(parts[3])
            rows.append((p, pp, cpu, rss))
        changed = True
        while changed:
            changed = False
            for p, pp, _, _ in rows:
                if pp in children and p not in children:
                    children.add(p)
                    changed = True
        total_cpu = sum(cpu for p, _, cpu, _ in rows if p in children)
        total_rss_mb = sum(rss for p, _, _, rss in rows if p in children) / 1024.0
        cpu_samples.append(total_cpu)
        rss_mb_samples.append(total_rss_mb)
        time.sleep(0.5)
    return {
        'median_cpu_pct': round(statistics.median(cpu_samples), 2),
        'median_rss_mb': round(statistics.median(rss_mb_samples), 1),
    }


def approve_control(cli: Path, env: dict[str, str], pid: int):
    proc = subprocess.Popen([str(cli), 'tabs'], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    for _ in range(30):
        res = subprocess.run([str(BGCAP_BIN), 'press', str(pid), 'Allow'], capture_output=True, text=True)
        if res.returncode == 0:
            break
        time.sleep(0.25)
    proc.wait(timeout=15)


def find_ref(outline: str, needle: str) -> str:
    for line in outline.splitlines():
        if needle in line:
            match = re.search(r'\[ref=(e\d+)\]', line)
            if match:
                return '@' + match.group(1)
    raise RuntimeError(f'Could not find ref for {needle!r} in:\n{outline}')


def run_agent_tasks(cli: Path, env: dict[str, str], port: int) -> list[dict]:
    base = f'http://127.0.0.1:{port}'
    tasks = []

    # 1. Form validation (open -i + batch)
    raw_bytes = len(PAGES['/form'].encode('utf-8'))
    rc1, out1, _, ms1 = run_cli(cli, ['open', '-i', f'{base}/form'], env)
    rc2, out2, _, ms2 = run_cli(cli, ['batch', '[{"action":"fill","ref":"@e1","text":"Ada Lovelace"},{"action":"fill","ref":"@e2","text":"ada@example.test"},{"action":"select","ref":"@e3","value":"dev"},{"action":"click","ref":"@e4"},{"action":"click","ref":"@e5"}]'], env)
    _, full_snap, _, _ = run_cli(cli, ['snapshot'], env)
    passed = rc1 == 0 and rc2 == 0 and 'Account ready for Ada Lovelace (dev)' in out2
    tasks.append({
        'id': 'form_validation',
        'name': 'Form validation (open -i + 5-step batch)',
        'passed': passed,
        'wall_ms': round(ms1 + ms2, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': len(full_snap.encode()),
        'myarc_compact_bytes': len(out1.encode()),
        'myarc_compact_tokens': est_tokens(len(out1.encode())),
    })
    run_cli(cli, ['close'], env)

    # 2. Sortable 40-row table
    raw_bytes = len(PAGES['/table'].encode('utf-8'))
    rc1, out1, _, ms1 = run_cli(cli, ['open', '-i', f'{base}/table'], env)
    sort_ref = find_ref(out1, 'Sort price ascending')
    rc2, out2, _, ms2 = run_cli(cli, ['click', sort_ref], env)
    _, full_snap, _, _ = run_cli(cli, ['snapshot'], env)
    passed = rc1 == 0 and rc2 == 0 and 'Cheapest:' in out2
    tasks.append({
        'id': 'sortable_table',
        'name': 'Sortable 40-row pricing table',
        'passed': passed,
        'wall_ms': round(ms1 + ms2, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': len(full_snap.encode()),
        'myarc_compact_bytes': len(out1.encode()),
        'myarc_compact_tokens': est_tokens(len(out1.encode())),
    })
    run_cli(cli, ['close'], env)

    # 3. Modal confirmation flow
    raw_bytes = len(PAGES['/modal'].encode('utf-8'))
    rc1, out1, _, ms1 = run_cli(cli, ['open', '-i', f'{base}/modal'], env)
    open_ref = find_ref(out1, 'Archive project')
    rc2, out2, _, ms2 = run_cli(cli, ['click', '-i', open_ref], env)
    input_ref = find_ref(out2, 'Type ARCHIVE')
    confirm_ref = find_ref(out2, 'Confirm archive')
    rc3, out3, _, ms3 = run_cli(cli, ['batch', json.dumps([
        {'action': 'fill', 'ref': input_ref, 'text': 'ARCHIVE'},
        {'action': 'click', 'ref': confirm_ref},
    ])], env)
    _, full_snap, _, _ = run_cli(cli, ['snapshot'], env)
    passed = rc1 == 0 and rc2 == 0 and rc3 == 0 and 'Status: archived' in out3
    tasks.append({
        'id': 'modal_flow',
        'name': 'Modal dialog confirmation flow',
        'passed': passed,
        'wall_ms': round(ms1 + ms2 + ms3, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': len(full_snap.encode()),
        'myarc_compact_bytes': len(out1.encode()),
        'myarc_compact_tokens': est_tokens(len(out1.encode())),
    })
    run_cli(cli, ['close'], env)

    # 4. Console error + failed network inspection
    raw_bytes = len(PAGES['/debug'].encode('utf-8'))
    rc1, _, _, ms1 = run_cli(cli, ['open', '-q', f'{base}/debug'], env)
    time.sleep(0.5)
    rc2, c_out, _, ms2 = run_cli(cli, ['console', '--level', 'error'], env)
    rc3, n_out, _, ms3 = run_cli(cli, ['network', '--errors-only'], env)
    passed = (
        rc1 == 0 and rc2 == 0 and rc3 == 0
        and 'PAYMENT_TIMEOUT' in c_out
        and 'TypeError' in c_out
        and '404' in n_out and '500' in n_out
    )
    diag_bytes = len(c_out.encode()) + len(n_out.encode())
    tasks.append({
        'id': 'console_network_debug',
        'name': 'Console errors + failed API network inspection',
        'passed': passed,
        'wall_ms': round(ms1 + ms2 + ms3, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': diag_bytes,
        'myarc_compact_bytes': diag_bytes,
        'myarc_compact_tokens': est_tokens(diag_bytes),
    })
    run_cli(cli, ['close'], env)

    # 5. Responsive viewport check (390x844 @2x -> reset)
    raw_bytes = len(PAGES['/responsive'].encode('utf-8'))
    rc1, _, _, ms1 = run_cli(cli, ['open', '-q', f'{base}/responsive'], env)
    rc2, _, _, ms2 = run_cli(cli, ['viewport', '390x844', '--scale', '2'], env)
    time.sleep(0.3)
    rc3, snap_m, _, ms3 = run_cli(cli, ['snapshot'], env)
    rc4, _, _, ms4 = run_cli(cli, ['viewport', 'reset'], env)
    passed = rc1 == 0 and rc2 == 0 and rc3 == 0 and rc4 == 0 and '390x844' in snap_m and 'MOBILE_NAV_VISIBLE' in snap_m
    tasks.append({
        'id': 'responsive_viewport',
        'name': 'Responsive 390x844 viewport check + reset',
        'passed': passed,
        'wall_ms': round(ms1 + ms2 + ms3, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': len(snap_m.encode()),
        'myarc_compact_bytes': len(snap_m.encode()),
        'myarc_compact_tokens': est_tokens(len(snap_m.encode())),
    })
    run_cli(cli, ['close'], env)

    # 6. Large 48 KiB JSON catalog with MYARC_MAX_INLINE_BYTES spooling
    raw_bytes = len(PAGES['/catalog'].encode('utf-8'))
    rc1, _, _, ms1 = run_cli(cli, ['open', '-q', f'{base}/catalog'], env)
    spool_env = env.copy()
    spool_env['MYARC_MAX_INLINE_BYTES'] = '4096'
    rc2, spooled_out, _, ms2 = run_cli(cli, ['text'], spool_env)
    passed = rc1 == 0 and rc2 == 0 and 'ok page.text' in spooled_out and 'json object' in spooled_out
    tasks.append({
        'id': 'large_catalog_spool',
        'name': '48 KiB catalog page with automatic spooling',
        'passed': passed,
        'wall_ms': round(ms1 + ms2, 1),
        'raw_html_bytes': raw_bytes,
        'raw_html_tokens': est_tokens(raw_bytes),
        'full_snapshot_bytes': raw_bytes,
        'myarc_compact_bytes': len(spooled_out.encode()),
        'myarc_compact_tokens': est_tokens(len(spooled_out.encode())),
    })
    run_cli(cli, ['close'], env)

    return tasks


def main():
    app = Path(os.environ.get('MYARC_APP', str(DEFAULT_APP)))
    cli = Path(os.environ.get('MYARC_CLI', str(DEFAULT_CLI)))
    if not app.exists():
        raise SystemExit(f'Missing app bundle: {app}')
    if not cli.exists():
        raise SystemExit(f'Missing CLI binary: {cli}')
    ensure_bgcapture()
    server, port = start_server(0)

    print('1/3 Measuring cold launch (3 runs)...', flush=True)
    cold = measure_cold_launch(app, runs=3)

    profile = Path(tempfile.mkdtemp(prefix='myarc-bench-profile-'))
    ctrl_dir = Path(tempfile.mkdtemp(prefix='myarc-bench-ctrl-'))
    os.chmod(ctrl_dir, 0o700)
    env = os.environ.copy()
    env['MYARC_CONTROL_DIR'] = str(ctrl_dir)

    pid = launch_bg_app(app, profile, ctrl_dir=ctrl_dir)
    try:
        wait_for_window(pid)
        time.sleep(2.0)
        approve_control(cli, env, pid)

        print('2/3 Running 6 CLI/MCP agent benchmark tasks...', flush=True)
        tasks = run_agent_tasks(cli, env, port)

        print('3/3 Measuring idle CPU & RSS (1 tab settled, then 10 tabs settled)...', flush=True)
        run_cli(cli, ['open', '-q', f'http://127.0.0.1:{port}/form'], env)
        time.sleep(3.0)
        idle_1 = sample_process_tree(pid, duration_s=5.0)

        for i in range(9):
            page = ['/form', '/table', '/modal', '/responsive'][i % 4]
            run_cli(cli, ['open', '-q', f'http://127.0.0.1:{port}{page}'], env)
        time.sleep(4.0)
        idle_10 = sample_process_tree(pid, duration_s=5.0)
    finally:
        kill_tree(pid)
        server.shutdown()
        shutil.rmtree(profile, ignore_errors=True)
        shutil.rmtree(ctrl_dir, ignore_errors=True)

    total_raw_tokens = sum(t['raw_html_tokens'] for t in tasks)
    total_myarc_tokens = sum(t['myarc_compact_tokens'] for t in tasks)
    savings_pct = round((1.0 - total_myarc_tokens / max(1, total_raw_tokens)) * 100.0, 1)
    results = {
        'environment': hardware_info(),
        'cold_launch': cold,
        'idle_1_tab': idle_1,
        'idle_10_tabs': idle_10,
        'tasks': tasks,
        'summary': {
            'tasks_passed': sum(1 for t in tasks if t['passed']),
            'tasks_total': len(tasks),
            'median_task_ms': round(statistics.median(t['wall_ms'] for t in tasks), 1),
            'total_raw_tokens': total_raw_tokens,
            'total_myarc_tokens': total_myarc_tokens,
            'token_savings_pct': savings_pct,
        },
    }
    out_path = Path(__file__).resolve().parent / 'results-macos.json'
    out_path.write_text(json.dumps(results, indent=2) + '\n')
    print(json.dumps(results['summary'], indent=2))
    print(f'Wrote {out_path}')
    if results['summary']['tasks_passed'] != results['summary']['tasks_total']:
        sys.exit(1)


if __name__ == '__main__':
    main()
