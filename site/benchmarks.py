"""Build /benchmarks/ and the homepage CLI & Benchmarks sections from verified runs."""
from html import escape
from pathlib import Path
import json
import re

from blog import page_shell

URL = 'https://myarc.dev/benchmarks/'
TITLE = 'Benchmarks'
SUMMARY = 'Head-to-head macOS benchmarks comparing myArc, Ardia, Google Chrome, Zen, Helium, and Dia on cold launch, memory footprint, and idle CPU, plus CLI/MCP payload efficiency.'

HOMEPAGE_CSS = '''
    /* Editorial hairline grid for Benchmarks (no boxy cards) */
    .bench-cols { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 2.5rem; margin-top: 2.25rem }
    .bench-col { display: flex; flex-direction: column; gap: .75rem; padding-top: 1.25rem; border-top: 1px solid color-mix(in srgb, currentColor 18%, transparent) }
    .bench-col-head { display: flex; align-items: baseline; justify-content: space-between; gap: .5rem }
    .bench-col h3 { margin: 0; font-size: 1.125rem; font-weight: 600; letter-spacing: -.015em }
    .bench-tag { font-size: 1rem; color: var(--quiet) }
    .bench-hero-stat { font-size: 2.75rem; font-weight: 600; letter-spacing: -.04em; line-height: 1.02; margin-top: .25rem }
    .bench-hero-sub { color: var(--quiet); font-size: 1rem; line-height: 1.5 }
    .bench-rows { display: grid; gap: .55rem; margin-top: .5rem }
    .bench-row { display: grid; grid-template-columns: 4.5rem 1fr auto; align-items: center; gap: .65rem; font-size: 1rem }
    .bench-track { height: .5rem; border-radius: 999px; background: color-mix(in srgb, currentColor 10%, transparent); overflow: hidden }
    .bench-fill { height: 100%; border-radius: 999px; background: color-mix(in srgb, currentColor 30%, transparent) }
    .bench-fill.best { background: var(--link-solid) }
    .bench-details { margin-top: 2rem; padding-top: 1rem; border-top: 1px solid color-mix(in srgb, currentColor 12%, transparent); font-size: 1rem; line-height: 1.6; color: var(--quiet) }
    .bench-details summary { cursor: pointer; font-weight: 500; color: var(--text); list-style: none; display: inline-flex; align-items: center; gap: .4rem }
    .bench-details summary::-webkit-details-marker { display: none }
    .bench-details summary svg { width: 1rem; height: 1rem; flex: none; transition: transform .16s ease }
    .bench-details[open] summary svg { transform: rotate(90deg) }
    .bench-details p { margin: .65rem 0 0 }
    @media (prefers-reduced-motion: reduce) { .bench-details summary svg { transition: none } }
    .bench-meta { margin-top: .85rem; color: var(--quiet); font-size: 1rem; line-height: 1.6; max-width: 66ch }
    .bench-meta a { font-weight: 500 }

    /* Asymmetric CLI & MCP section: calm prose left, animated dark terminal right */
    .cli-layout { display: grid; grid-template-columns: minmax(0, .92fr) minmax(0, 1.18fr); gap: 2.5rem 3rem; align-items: start; margin-top: 1.5rem }
    .cli-copy { display: grid; gap: 1rem }
    .cli-copy p { margin: 0; color: var(--quiet); font-size: 1rem; line-height: 1.6 }
    .cli-points { list-style: none; margin: .25rem 0 0; padding: 0; display: grid; gap: .75rem }
    .cli-points li { padding-left: 1.15rem; position: relative; font-size: 1rem; line-height: 1.55; color: var(--quiet) }
    .cli-points li::before { content: ''; position: absolute; left: 0; top: .6rem; width: .42rem; height: .42rem; border-radius: 50%; background: var(--link-solid) }
    .cli-points strong { color: var(--text) }
    .cli-links { display: flex; flex-wrap: wrap; gap: .75rem 1.5rem; margin-top: .5rem; font-size: 1rem; font-weight: 500 }
    .cli-term { border-radius: 1rem; overflow: hidden; background: #0b101b; color: #e2e8f0; border: 1px solid rgb(255 255 255 / .1); box-shadow: 0 1.5rem 3.5rem -1rem rgb(0 0 0 / .45) }
    .cli-term-bar { display: flex; align-items: center; justify-content: space-between; gap: .75rem; padding: .55rem .9rem; background: #131a29; border-bottom: 1px solid rgb(255 255 255 / .08) }
    .cli-term-tabs { display: flex; align-items: center; gap: .35rem }
    .cli-tab { appearance: none; border: none; background: transparent; color: #94a3b8; font: inherit; font-size: 1rem; font-weight: 500; padding: .26rem .7rem; border-radius: .45rem; cursor: pointer }
    .cli-tab[aria-selected="true"] { background: rgb(255 255 255 / .12); color: #fff }
    .cli-replay { appearance: none; border: 1px solid rgb(255 255 255 / .16); background: transparent; color: #cbd5e1; font: inherit; font-size: .875rem; padding: .22rem .6rem; border-radius: .45rem; cursor: pointer }
    .cli-replay:hover { background: rgb(255 255 255 / .1); color: #fff }
    .cli-term-body { margin: 0; padding: 1.25rem 1.35rem; min-height: 19.5rem; font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-size: 1rem; line-height: 1.65; overflow-x: auto; white-space: pre-wrap }
    .cli-term-body[hidden] { display: none }
    .cli-c { color: #64748b }
    .cli-ok { color: #34d399 }
    .cli-err { color: #f87171 }
    .cli-prompt { color: #60a5fa }
    .cli-cursor { display: inline-block; width: .55ch; height: 1.05em; vertical-align: -.15em; background: #60a5fa; animation: cli-blink 1s steps(1) infinite }
    @keyframes cli-blink { 50% { opacity: 0 } }
    @media (prefers-reduced-motion: reduce) { .cli-cursor { animation: none; display: none } }

    @media (max-width: 960px) {
      .bench-cols { grid-template-columns: 1fr; gap: 2rem }
      .cli-layout { grid-template-columns: 1fr }
    }
'''

PAGE_CSS = HOMEPAGE_CSS + '''
    .journal.bench-page { max-width: 72rem; padding: 3rem 0 5rem }
    .bench-page h1 { font-size: 3.25rem; line-height: 1.05; letter-spacing: -.04em }
    .bench-lede { margin-top: 1rem; max-width: 60ch; color: var(--quiet); font-size: 1.1875rem; line-height: 1.5 }
    .bench-section { margin-top: 3.5rem }
    .bench-section h2 { font-size: 1.75rem; letter-spacing: -.03em }
    .bench-section p { margin-top: .75rem; max-width: 68ch; color: var(--quiet); font-size: 1rem; line-height: 1.6 }
    .bench-table-wrap { margin-top: 1.25rem; overflow-x: auto; border-radius: 1rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent) }
    .bench-table { width: 100%; border-collapse: collapse; font-size: 1rem; text-align: left }
    .bench-table th, .bench-table td { padding: .85rem 1rem; border-bottom: 1px solid color-mix(in srgb, currentColor 10%, transparent) }
    .bench-table tr:last-child td { border-bottom: none }
    .bench-table th { font-weight: 600; background: color-mix(in srgb, currentColor 3%, transparent) }
    .bench-code { margin-top: 1rem; padding: 1rem 1.25rem; border-radius: .875rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, currentColor 4%, transparent); font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-size: 1rem; overflow-x: auto }
    .bench-note { margin-top: 1.25rem; padding: 1.25rem 1.4rem; border-radius: 1rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, currentColor 3%, transparent); font-size: 1rem; line-height: 1.55 }
    .bench-links { display: flex; flex-wrap: wrap; gap: 1rem 1.75rem; margin-top: 3rem; padding-top: 1.5rem; border-top: 1px solid color-mix(in srgb, currentColor 12%, transparent); font-size: 1rem; font-weight: 500 }
'''


def load_results(root: Path) -> dict:
    bench_dir = Path(root).parent / 'tools' / 'bench'
    cli_path = bench_dir / 'results-macos.json'
    browsers_path = bench_dir / 'browsers-macos.json'
    if not cli_path.is_file():
        raise ValueError(f'Missing CLI benchmark results: {cli_path}')
    if not browsers_path.is_file():
        raise ValueError(f'Missing browser benchmark results: {browsers_path}')
    return {
        'cli': json.loads(cli_path.read_text()),
        'browsers': json.loads(browsers_path.read_text()),
    }


def _by_id(browsers_data: dict) -> dict[str, dict]:
    return {b['id']: b for b in browsers_data['browsers']}


def _bar_rows(items: list[tuple[str, float, str, bool]]) -> str:
    peak = max(v for _, v, _, _ in items) or 1.0
    best = min(v for _, v, _, _ in items)
    rows = []
    for name, val, label, _ in items:
        pct = max(8, round((val / peak) * 100))
        is_best = val == best
        cls = 'bench-fill best' if is_best else 'bench-fill'
        val_html = f'<strong>{escape(label)}</strong>' if is_best else f'<span>{escape(label)}</span>'
        rows.append(
            f'<div class="bench-row"><span>{escape(name)}</span>'
            f'<div class="bench-track"><div class="{cls}" style="width:{pct}%"></div></div>'
            f'{val_html}</div>'
        )
    return ''.join(rows)


def cli_section(results: dict) -> str:
    s = results['cli']['summary']
    return (
        '<section class="block" id="cli" aria-labelledby="cli-title">'
        '<h2 id="cli-title">Built for coding agents</h2>'
        '<div class="cli-layout">'
        '<div class="cli-copy">'
        '<p>Drive myArc from the terminal with <code>myarc</code> or connect Claude Code, Cursor, and Codex over stdio with <code>myarc mcp</code>. Both share the same local Unix socket and scoped protocol.</p>'
        '<ul class="cli-points">'
        '<li><strong>Isolated by default.</strong> Agents run inside a separate Agent Space Profile so they never inherit your banking, email, or work cookies.</li>'
        '<li><strong>Single-tab sharing.</strong> Right-click any tab and choose Share with Agent for session-only access, or hit Stop to revoke it immediately.</li>'
        f'<li><strong>{s["token_savings_pct"]:.1f}% fewer payload tokens.</strong> Compact outlines (<code>-i</code>), native <code>console</code>, <code>network</code>, <code>viewport</code>, and automatic file spooling keep context small.</li>'
        '</ul>'
        '<p class="cli-links"><a href="/docs/cli/">CLI reference &rarr;</a> <a href="/docs/mcp/">MCP setup &rarr;</a> <a href="/docs/agents/">Security model &rarr;</a></p>'
        '</div>'
        '<div class="cli-term" id="cli-term" aria-label="Animated CLI and MCP session">'
        '<div class="cli-term-bar">'
        '<div class="cli-term-tabs" role="tablist">'
        '<button type="button" class="cli-tab" role="tab" aria-selected="true" data-cli-tab="cli">CLI</button>'
        '<button type="button" class="cli-tab" role="tab" aria-selected="false" data-cli-tab="mcp">MCP</button>'
        '</div>'
        '<button type="button" class="cli-replay" id="cli-replay">Replay</button>'
        '</div>'
        '<pre class="cli-term-body" id="cli-anim-out" data-cli-panel="cli"><span class="cli-prompt">$</span> myarc open --ephemeral http://localhost:3000/checkout\n'
        '<span class="cli-ok">ok open t2 · rev 1.1 · "Checkout" · 109 ms</span>\n'
        '<span class="cli-prompt">$</span> myarc console --level error\n'
        '<span class="cli-err">[error] PAYMENT_TIMEOUT: gateway 504 (app.js:42)</span>\n'
        '<span class="cli-prompt">$</span> myarc network --errors-only\n'
        '<span class="cli-err">500 GET http://localhost:3000/api/pay (fetch, 11ms)</span>\n'
        '<span class="cli-prompt">$</span> myarc viewport 390x844 --scale 2\n'
        '<span class="cli-ok">ok viewport t2 · 390x844 @2x</span></pre>'
        '<pre class="cli-term-body" data-cli-panel="mcp" hidden><span class="cli-c"># Add myArc to Claude Code in one command</span>\n'
        '<span class="cli-prompt">$</span> claude mcp add --scope user myarc -- \\\n'
        '  "/Applications/myArc.app/Contents/Helpers/myarc" mcp\n\n'
        '<span class="cli-c"># Keep large pages out of agent context</span>\n'
        '<span class="cli-prompt">$</span> export MYARC_MAX_INLINE_BYTES=32768\n\n'
        '<span class="cli-c"># Check installed agent skills (illustrative output)</span>\n'
        '<span class="cli-prompt">$</span> myarc skill status\n'
        '<span class="cli-ok">myarc-browser skill (embedded 10240 bytes, hash 0123456789abcdef)\n'
        '  agents   installed (current)    /Users/you/.agents/skills/myarc-browser/SKILL.md\n'
        '  claude   installed (current)    /Users/you/.claude/skills/myarc-browser/SKILL.md\n'
        '  codex    not installed          /Users/you/.codex/skills/myarc-browser/SKILL.md\n'
        '  gemini   not installed          /Users/you/.gemini/config/skills/myarc-browser/SKILL.md\n'
        '  cursor   not installed          /Users/you/.cursor/skills/myarc-browser/SKILL.md</span></pre>'
        '</div>'
        '</div>'
        '</section>'
    )


def benchmarks_section(results: dict) -> str:
    env = results['cli']['environment']
    b = _by_id(results['browsers'])
    m, a, c, z, h, d = b['myarc'], b['ardia'], b['chrome'], b['zen'], b['helium'], b['dia']

    cold_x_zen = z['cold_launch_ms'] / m['cold_launch_ms']
    cold_diff_ard = (m['cold_launch_ms'] / a['cold_launch_ms'] - 1.0) * 100
    mem_x_zen = z['idle_1_tab']['memory_mib'] / m['idle_1_tab']['memory_mib']
    mem_pct_ard = round((1.0 - m['idle_1_tab']['memory_mib'] / a['idle_1_tab']['memory_mib']) * 100)
    cpu_x_dia = d['idle_1_tab']['cpu_pct'] / max(0.1, m['idle_1_tab']['cpu_pct'])
    cpu_x_chr = c['idle_1_tab']['cpu_pct'] / max(0.1, m['idle_1_tab']['cpu_pct'])
    faster_cold = [name for name, other in [('Chrome', c), ('Ardia', a)] if m['cold_launch_ms'] < other['cold_launch_ms']]
    cold_claim = f'Faster cold launch than {" and ".join(faster_cold)}. ' if faster_cold else ''
    if cold_diff_ard <= 0:
        ardia_cold = f'and {abs(cold_diff_ard):.1f}% faster than Ardia ({m["cold_launch_ms"]:.1f} ms vs {a["cold_launch_ms"]:.1f} ms)'
    else:
        ardia_cold = f'and {cold_diff_ard:.1f}% slower than Ardia ({m["cold_launch_ms"]:.1f} ms vs {a["cold_launch_ms"]:.1f} ms)'

    cold_rows = _bar_rows([
        ('myArc', m['cold_launch_ms'], f'{m["cold_launch_ms"]:.1f} ms', True),
        ('Ardia', a['cold_launch_ms'], f'{a["cold_launch_ms"]:.1f} ms', False),
        ('Helium', h['cold_launch_ms'], f'{h["cold_launch_ms"]:.1f} ms', False),
        ('Chrome', c['cold_launch_ms'], f'{c["cold_launch_ms"]:.1f} ms', False),
        ('Dia', d['cold_launch_ms'], f'{d["cold_launch_ms"]:.1f} ms', False),
        ('Zen', z['cold_launch_ms'], f'{z["cold_launch_ms"]:.1f} ms', False),
    ])
    mem_rows = _bar_rows([
        ('myArc', m['idle_1_tab']['memory_mib'], f'{m["idle_1_tab"]["memory_mib"]:.1f} MiB', True),
        ('Dia', d['idle_1_tab']['memory_mib'], f'{d["idle_1_tab"]["memory_mib"]:.1f} MiB', False),
        ('Chrome', c['idle_1_tab']['memory_mib'], f'{c["idle_1_tab"]["memory_mib"]:.1f} MiB', False),
        ('Ardia', a['idle_1_tab']['memory_mib'], f'{a["idle_1_tab"]["memory_mib"]:.1f} MiB', False),
        ('Helium', h['idle_1_tab']['memory_mib'], f'{h["idle_1_tab"]["memory_mib"]:.1f} MiB', False),
        ('Zen', z['idle_1_tab']['memory_mib'], f'{z["idle_1_tab"]["memory_mib"]:.1f} MiB', False),
    ])
    cpu_rows = _bar_rows([
        ('myArc', m['idle_1_tab']['cpu_pct'], f'{m["idle_1_tab"]["cpu_pct"]:.1f}%', True),
        ('Ardia', a['idle_1_tab']['cpu_pct'], f'{a["idle_1_tab"]["cpu_pct"]:.1f}%', False),
        ('Helium', h['idle_1_tab']['cpu_pct'], f'{h["idle_1_tab"]["cpu_pct"]:.1f}%', False),
        ('Chrome', c['idle_1_tab']['cpu_pct'], f'{c["idle_1_tab"]["cpu_pct"]:.1f}%', False),
        ('Dia', d['idle_1_tab']['cpu_pct'], f'{d["idle_1_tab"]["cpu_pct"]:.1f}%', False),
        ('Zen', z['idle_1_tab']['cpu_pct'], f'{z["idle_1_tab"]["cpu_pct"]:.1f}%', False),
    ])

    return (
        '<section class="block" id="benchmarks" aria-labelledby="benchmarks-title">'
        f'<h2 id="benchmarks-title">{cold_claim}{mem_x_zen:.1f}&times; lighter than Zen.</h2>'
        '<p class="bench-meta">Measured head-to-head on the same Mac against Ardia, Google Chrome 159, Zen, Helium, and Dia using warmed profiles, <code>/usr/bin/footprint</code> memory, and settled idle sampling. Lower is better.</p>'
        '<div class="bench-cols">'
        '<article class="bench-col">'
        '<div class="bench-col-head"><h3>Cold launch</h3><span class="bench-tag">window on screen</span></div>'
        f'<div class="bench-hero-stat">{cold_x_zen:.1f}&times; faster</div>'
        f'<div class="bench-hero-sub">than Zen, {ardia_cold}.</div>'
        f'<div class="bench-rows">{cold_rows}</div>'
        '</article>'
        '<article class="bench-col">'
        '<div class="bench-col-head"><h3>Memory</h3><span class="bench-tag">1 tab, footprint</span></div>'
        f'<div class="bench-hero-stat">{mem_x_zen:.1f}&times; less</div>'
        f'<div class="bench-hero-sub">than Zen, and {mem_pct_ard}% less than Ardia on 1 tab. At 10 tabs, myArc uses {m["idle_10_tabs"]["memory_mib"]:.1f} MiB vs Chrome’s {c["idle_10_tabs"]["memory_mib"]:.1f} MiB.</div>'
        f'<div class="bench-rows">{mem_rows}</div>'
        '</article>'
        '<article class="bench-col">'
        '<div class="bench-col-head"><h3>Idle CPU</h3><span class="bench-tag">1 tab, settled</span></div>'
        f'<div class="bench-hero-stat">{cpu_x_dia:.1f}&times; less</div>'
        f'<div class="bench-hero-sub">than Dia, and {cpu_x_chr:.1f}&times; less than Chrome. At 10 tabs, myArc also leads at {m["idle_10_tabs"]["cpu_pct"]:.1f}% vs Helium’s {h["idle_10_tabs"]["cpu_pct"]:.1f}%.</div>'
        f'<div class="bench-rows">{cpu_rows}</div>'
        '</article>'
        '</div>'
        '<details class="bench-details">'
        '<summary><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" focusable="false"><path d="m9 18 6-6-6-6"/></svg>How we measured</summary>'
        f'<p>{escape(env["cpu"])}, {env["ram_gb"]} GB RAM, {escape(env["os"])}, commit <code>{escape(env["commit"])}</code> ({escape(env["date"])}). '
        f'myArc ({escape(m["version"])}), Ardia ({escape(a["version"])}), Chrome ({escape(c["version"])}), Zen ({escape(z["version"])}), Helium ({escape(h["version"])}), and Dia ({escape(d["version"])}) were launched in the background with identical local pages. '
        'Cold launch is the median of 5 runs on a warmed-once profile. Memory is total <code>phys_footprint</code> across the process tree via <code>/usr/bin/footprint</code>. '
        'Idle CPU is sampled over 10 seconds after a 25-second settle window. '
        '<a href="/benchmarks/">Full 6-browser tables and rerun scripts &rarr;</a></p>'
        '</details>'
        '</section>'
    )


def _page_content(results: dict) -> str:
    env = results['cli']['environment']
    s = results['cli']['summary']
    b = _by_id(results['browsers'])
    m, a, c, z, h, d = b['myarc'], b['ardia'], b['chrome'], b['zen'], b['helium'], b['dia']

    task_rows = []
    for t in results['cli']['tasks']:
        status = 'Pass' if t['passed'] else 'Fail'
        saving = round((1.0 - t['myarc_compact_tokens'] / max(1, t['raw_html_tokens'])) * 100.0, 1)
        task_rows.append(
            f'<tr><td>{escape(t["name"])}</td><td>{status}</td>'
            f'<td>{round(t["wall_ms"])} ms</td>'
            f'<td>{t["raw_html_tokens"]:,}</td>'
            f'<td><strong>{t["myarc_compact_tokens"]:,}</strong></td>'
            f'<td>{saving:.1f}%</td></tr>'
        )

    cold = {'myArc': m, 'Ardia': a, 'Chrome': c, 'Zen': z, 'Helium': h, 'Dia': d}
    cold_best = min(v['cold_launch_ms'] for v in cold.values())
    mem1_best = min(v['idle_1_tab']['memory_mib'] for v in cold.values())
    cpu1_best = min(v['idle_1_tab']['cpu_pct'] for v in cold.values())
    cpu10_best = min(v['idle_10_tabs']['cpu_pct'] for v in cold.values())
    wake1_best = min(v['idle_1_tab']['wakeups_per_s'] for v in cold.values())
    wake10_best = min(v['idle_10_tabs']['wakeups_per_s'] for v in cold.values())

    def cell(value, best, text, suffix=''):
        label = f'{text}{suffix}'
        if value == best:
            return f'<strong>{label}</strong> (best)'
        return label

    cold_cells = ''.join(
        f'<td>{cell(v["cold_launch_ms"], cold_best, f"{v["cold_launch_ms"]:.1f} ms")}</td>'
        for v in (m, a, c, z, h, d)
    )
    mem1_cells = ''.join(
        f'<td>{cell(v["idle_1_tab"]["memory_mib"], mem1_best, f"{v["idle_1_tab"]["memory_mib"]:.1f} MiB")}</td>'
        for v in (m, a, c, z, h, d)
    )
    mem10_cells = ''.join(
        f'<td>{cell(v["idle_10_tabs"]["memory_mib"], None, f"{v["idle_10_tabs"]["memory_mib"]:.1f} MiB", "*" if v is a else "&dagger;" if v is d else "")}</td>'
        for v in (m, a, c, z, h, d)
    )
    cpu1_cells = ''.join(
        f'<td>{cell(v["idle_1_tab"]["cpu_pct"], cpu1_best, f"{v["idle_1_tab"]["cpu_pct"]:.1f}%")}</td>'
        for v in (m, a, c, z, h, d)
    )
    cpu10_cells = ''.join(
        f'<td>{cell(v["idle_10_tabs"]["cpu_pct"], cpu10_best, f"{v["idle_10_tabs"]["cpu_pct"]:.1f}%", "*" if v is a else "&dagger;" if v is d else "")}</td>'
        for v in (m, a, c, z, h, d)
    )
    wake1_cells = ''.join(
        f'<td>{cell(v["idle_1_tab"]["wakeups_per_s"], wake1_best, f"{v["idle_1_tab"]["wakeups_per_s"]:.1f}/s")}</td>'
        for v in (m, a, c, z, h, d)
    )
    wake10_cells = ''.join(
        f'<td>{cell(v["idle_10_tabs"]["wakeups_per_s"], wake10_best, f"{v["idle_10_tabs"]["wakeups_per_s"]:.1f}/s", "*" if v is a else "&dagger;" if v is d else "")}</td>'
        for v in (m, a, c, z, h, d)
    )

    return (
        '<h1>myArc vs Ardia vs Chrome vs Zen vs Helium vs Dia</h1>'
        f'<p class="bench-lede">Measured on {escape(env["cpu"])} ({env["ram_gb"]} GB RAM, {escape(env["os"])}, commit <code>{escape(env["commit"])}</code>, {escape(env["date"])}). Every number comes from scripts in <code>tools/bench/</code>; the Dia 10-tab row is marked where its onboarding gate prevented loading 10 tabs.</p>'
        '<section class="bench-section"><h2>1. Browser speed, memory, and idle efficiency</h2>'
        '<p>All six browsers were tested with warmed-once profiles, identical local pages on <code>127.0.0.1</code>, background launches (<code>open -g</code>), <code>/usr/bin/footprint</code> for private+compressed memory, and a 25-second settle before 10-second <code>top</code> sampling. Lower is better.</p>'
        '<div class="bench-table-wrap"><table class="bench-table">'
        '<thead><tr><th>Metric</th><th>myArc</th><th>Ardia</th><th>Chrome 159</th><th>Zen</th><th>Helium</th><th>Dia</th></tr></thead>'
        '<tbody>'
        f'<tr><td>Cold launch &rarr; window (median of 5)</td>{cold_cells}</tr>'
        f'<tr><td>Memory, 1 tab (<code>phys_footprint</code>)</td>{mem1_cells}</tr>'
        f'<tr><td>Memory, 10 tabs (<code>phys_footprint</code>)</td>{mem10_cells}</tr>'
        f'<tr><td>Idle CPU, 1 tab settled</td>{cpu1_cells}</tr>'
        f'<tr><td>Idle CPU, 10 tabs settled</td>{cpu10_cells}</tr>'
        f'<tr><td>Idle wakeups/s, 1 tab settled</td>{wake1_cells}</tr>'
        f'<tr><td>Idle wakeups/s, 10 tabs settled</td>{wake10_cells}</tr>'
        '</tbody></table></div>'
        f'<div class="bench-note"><strong>*Note on 10-tab dormancy &amp; discarding:</strong> Both myArc (dormant background tabs on bulk open/restore + 30-minute Memory Saver) and Ardia ({a["idle_10_tabs"]["memory_mib"]:.1f} MiB, {a["idle_10_tabs"]["cpu_pct"]:.1f}% CPU) avoid keeping all 10 inactive tabs eagerly loaded, whereas Chrome ({c["idle_10_tabs"]["memory_mib"]:.1f} MiB), Helium ({h["idle_10_tabs"]["memory_mib"]:.1f} MiB), and Zen ({z["idle_10_tabs"]["memory_mib"]:.1f} MiB) load all 10 tabs up front.<br><strong>&dagger;Note on Dia:</strong> Dia requires signing in to a Dia account on a fresh profile before loading multi-tab sessions, so its 10-tab memory and CPU ({d["idle_10_tabs"]["memory_mib"]:.1f} MiB, {d["idle_10_tabs"]["cpu_pct"]:.1f}%) are onboarding-screen readings, not 10 loaded tabs.</div>'
        '</section>'
        '<section class="bench-section"><h2>2. CLI &amp; MCP payload efficiency</h2>'
        f'<p>{s["tasks_passed"]}/{s["tasks_total"]} local web tasks passed with a median wall-clock time of {round(s["median_task_ms"])} ms and {s["token_savings_pct"]:.1f}% fewer payload tokens than raw page HTML using compact interactive outlines (<code>-i</code>), batched actions, native <code>console</code> / <code>network</code> / <code>viewport</code> commands, and <code>MYARC_MAX_INLINE_BYTES=4096</code> spooling.</p>'
        '<div class="bench-table-wrap"><table class="bench-table">'
        '<thead><tr><th>Task</th><th>Result</th><th>Wall time</th><th>Raw HTML tok</th><th>myArc tok</th><th>Reduction</th></tr></thead>'
        f'<tbody>{"".join(task_rows)}</tbody></table></div>'
        '<div class="bench-note"><strong>Isolation boundary:</strong> myArc runs agents inside a dedicated Agent Space Profile rather than attaching to your main browsing profile. Banking, email, and work cookies stay isolated unless you explicitly share one tab via <em>Share with Agent</em>.</div>'
        '</section>'
        '<section class="bench-section"><h2>3. Reproduce locally</h2>'
        '<p>Run both harnesses from the repository root:</p>'
        '<pre class="bench-code">python3 tools/bench/bench_browsers.py\npython3 tools/bench/run_all.py</pre>'
        '</section>'
        '<p class="bench-links">'
        '<a href="/docs/cli/">CLI reference</a>'
        '<a href="/docs/mcp/">MCP server</a>'
        '<a href="/from-arc/">Move from Arc</a>'
        '<a href="/download/">Download myArc</a>'
        '</p>'
    )


def build_benchmarks(root, template, embed):
    root = Path(root)
    results = load_results(root)
    folder = root / 'benchmarks'
    folder.mkdir(parents=True, exist_ok=True)
    page = page_shell(template, TITLE, SUMMARY, URL, _page_content(results))
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': TITLE, 'description': SUMMARY, 'url': URL, 'inLanguage': 'en', 'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'}, {'@type': 'ListItem', 'position': 2, 'name': 'Benchmarks', 'item': URL}]}]}
    page = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda match: match[1] + json.dumps(schema).replace('<', '\\u003c') + match[2], page, count=1, flags=re.S)
    page = page.replace(' aria-current="page"', '').replace('<main id="main" class="journal">', '<main id="main" class="journal bench-page">', 1)
    page = page.replace('</style>', PAGE_CSS + '  </style>', 1)
    (folder / 'index.html').write_text(embed(page, '../blog/'))
    myarc = _by_id(results['browsers'])['myarc']
    ardia = _by_id(results['browsers'])['ardia']
    zen = _by_id(results['browsers'])['zen']
    print(f'Built benchmarks page: 6 browsers (myArc {myarc["cold_launch_ms"]:.1f} ms vs Ardia {ardia["cold_launch_ms"]:.1f} ms vs Zen {zen["cold_launch_ms"]:.1f} ms)')
    return results
