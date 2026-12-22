"""Build /benchmarks/ and the homepage benchmarks section from verified runs."""
from html import escape
from pathlib import Path
import json
import re

from blog import page_shell

URL = 'https://myarc.dev/benchmarks/'
TITLE = 'Benchmarks'
SUMMARY = 'Reproducible myArc CLI/MCP payload efficiency and browser performance baselines on macOS, with full methodology and rerun scripts.'

HOMEPAGE_CSS = '''
    .bench-grid { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 1rem; margin-top: 1.75rem }
    .bench-card { padding: 1.25rem 1.35rem; border-radius: 1.125rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, var(--page) 84%, transparent) }
    .bench-val { display: block; font-size: 2rem; font-weight: 600; letter-spacing: -.035em; line-height: 1.05 }
    .bench-label { display: block; margin-top: .4rem; color: var(--quiet); font-size: .9375rem; line-height: 1.35 }
    .bench-bars { display: grid; gap: .75rem; margin-top: 1.5rem; padding: 1.25rem 1.35rem; border-radius: 1.125rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, currentColor 2.5%, transparent) }
    .bench-bar-row { display: grid; grid-template-columns: minmax(0, 13rem) 1fr auto; align-items: center; gap: .85rem; font-size: .9375rem }
    .bench-track { height: .65rem; border-radius: 999px; background: color-mix(in srgb, currentColor 10%, transparent); overflow: hidden }
    .bench-fill { height: 100%; border-radius: 999px; background: var(--link-solid) }
    .bench-fill.raw { background: color-mix(in srgb, currentColor 34%, transparent) }
    .bench-meta { margin-top: 1rem; color: var(--quiet); font-size: .9375rem; line-height: 1.5 }
    .bench-meta a { font-weight: 500 }
    @media (max-width: 820px) {
      .bench-grid { grid-template-columns: repeat(2, minmax(0, 1fr)) }
      .bench-bar-row { grid-template-columns: 1fr; gap: .35rem }
    }
'''

PAGE_CSS = HOMEPAGE_CSS + '''
    .journal.bench-page { max-width: 72rem; padding: 3rem 0 5rem }
    .bench-page h1 { font-size: 3.25rem; line-height: 1.05; letter-spacing: -.04em }
    .bench-lede { margin-top: 1rem; max-width: 58ch; color: var(--quiet); font-size: 1.125rem; line-height: 1.5 }
    .bench-section { margin-top: 3.5rem }
    .bench-section h2 { font-size: 1.75rem; letter-spacing: -.03em }
    .bench-section p { margin-top: .75rem; max-width: 68ch; color: var(--quiet); line-height: 1.55 }
    .bench-table-wrap { margin-top: 1.25rem; overflow-x: auto; border-radius: 1rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent) }
    .bench-table { width: 100%; border-collapse: collapse; font-size: .9375rem; text-align: left }
    .bench-table th, .bench-table td { padding: .8rem 1rem; border-bottom: 1px solid color-mix(in srgb, currentColor 10%, transparent) }
    .bench-table tr:last-child td { border-bottom: none }
    .bench-table th { font-weight: 600; background: color-mix(in srgb, currentColor 3%, transparent) }
    .bench-code { margin-top: 1rem; padding: 1rem 1.25rem; border-radius: .875rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, currentColor 4%, transparent); font-family: ui-monospace, SFMono-Regular, Menlo, monospace; font-size: .9rem; overflow-x: auto }
    .bench-note { margin-top: 1.25rem; padding: 1.15rem 1.35rem; border-radius: 1rem; border: 1px solid color-mix(in srgb, currentColor 12%, transparent); background: color-mix(in srgb, currentColor 3%, transparent) }
    .bench-links { display: flex; flex-wrap: wrap; gap: 1rem 1.75rem; margin-top: 3rem; padding-top: 1.5rem; border-top: 1px solid color-mix(in srgb, currentColor 12%, transparent); font-weight: 500 }
'''


def load_results(root: Path) -> dict:
    path = Path(root).parent / 'tools' / 'bench' / 'results-macos.json'
    if not path.is_file():
        raise ValueError(f'Missing benchmark results: {path}')
    return json.loads(path.read_text())


def homepage_section(results: dict) -> str:
    s = results['summary']
    env = results['environment']
    cold = results['cold_launch']
    idle1 = results['idle_1_tab']
    raw_tok = s['total_raw_tokens']
    myarc_tok = s['total_myarc_tokens']
    myarc_pct = max(4, round((myarc_tok / max(1, raw_tok)) * 100))
    return (
        '<section class="block" id="benchmarks" aria-labelledby="benchmarks-title">'
        '<h2 id="benchmarks-title">Measured, not guessed</h2>'
        '<p class="bench-meta">Compact accessibility outlines (<code>-i</code>) and automatic spooling (<code>MYARC_MAX_INLINE_BYTES</code>) keep agent context small while isolating agents inside Agent Space instead of exposing your main browsing profile.</p>'
        '<div class="bench-grid">'
        f'<div class="bench-card"><span class="bench-val">{s["token_savings_pct"]:.1f}%</span><span class="bench-label">Fewer payload tokens across 6 local web tasks</span></div>'
        f'<div class="bench-card"><span class="bench-val">{round(s["median_task_ms"])} ms</span><span class="bench-label">Median wall-clock per CLI task ({s["tasks_passed"]}/{s["tasks_total"]} passed)</span></div>'
        f'<div class="bench-card"><span class="bench-val">{round(cold["median_ms"])} ms</span><span class="bench-label">Cold launch to first window ({escape(env["os"])})</span></div>'
        f'<div class="bench-card"><span class="bench-val">{idle1["median_cpu_pct"]:.1f}%</span><span class="bench-label">Settled idle CPU across process tree (1 tab)</span></div>'
        '</div>'
        '<div class="bench-bars" aria-label="Total payload token comparison across 6 tasks">'
        f'<div class="bench-bar-row"><span>myArc compact CLI / MCP</span><div class="bench-track"><div class="bench-fill" style="width:{myarc_pct}%"></div></div><strong>{myarc_tok:,} tok</strong></div>'
        f'<div class="bench-bar-row"><span>Raw page HTML baseline</span><div class="bench-track"><div class="bench-fill raw" style="width:100%"></div></div><span>{raw_tok:,} tok</span></div>'
        '</div>'
        f'<p class="bench-meta">Measured on {escape(env["cpu"])} ({env["ram_gb"]} GB RAM, {escape(env["os"])}, commit <code>{escape(env["commit"])}</code>). '
        '<a href="/benchmarks/">Full methodology and rerun script &rarr;</a> · <a href="/docs/cli/">CLI reference &rarr;</a></p>'
        '</section>'
    )


def _page_content(results: dict) -> str:
    s = results['summary']
    env = results['environment']
    cold = results['cold_launch']
    idle1 = results['idle_1_tab']
    idle10 = results['idle_10_tabs']
    raw_tok = s['total_raw_tokens']
    myarc_tok = s['total_myarc_tokens']
    myarc_pct = max(4, round((myarc_tok / max(1, raw_tok)) * 100))

    task_rows = []
    for t in results['tasks']:
        status = 'Pass' if t['passed'] else 'Fail'
        saving = round((1.0 - t['myarc_compact_tokens'] / max(1, t['raw_html_tokens'])) * 100.0, 1)
        task_rows.append(
            f'<tr><td>{escape(t["name"])}</td><td>{status}</td>'
            f'<td>{round(t["wall_ms"])} ms</td>'
            f'<td>{t["raw_html_tokens"]:,}</td>'
            f'<td><strong>{t["myarc_compact_tokens"]:,}</strong></td>'
            f'<td>{saving:.1f}%</td></tr>'
        )

    return (
        '<h1>Benchmarks</h1>'
        f'<p class="bench-lede">Reproducible CLI/MCP payload efficiency and browser performance baselines measured on {escape(env["cpu"])} ({env["ram_gb"]} GB RAM, {escape(env["os"])}, commit <code>{escape(env["commit"])}</code>, {escape(env["date"])}).</p>'
        '<div class="bench-grid">'
        f'<div class="bench-card"><span class="bench-val">{s["token_savings_pct"]:.1f}%</span><span class="bench-label">Payload token reduction across 6 tasks</span></div>'
        f'<div class="bench-card"><span class="bench-val">{round(s["median_task_ms"])} ms</span><span class="bench-label">Median wall-clock per task ({s["tasks_passed"]}/{s["tasks_total"]} pass)</span></div>'
        f'<div class="bench-card"><span class="bench-val">{round(cold["median_ms"])} ms</span><span class="bench-label">Cold launch to first window (median of {cold["runs"]})</span></div>'
        f'<div class="bench-card"><span class="bench-val">{idle1["median_cpu_pct"]:.1f}%</span><span class="bench-label">Settled idle CPU, 1 tab ({idle10["median_cpu_pct"]:.1f}% at 10 tabs)</span></div>'
        '</div>'
        '<section class="bench-section"><h2>1. CLI &amp; MCP payload efficiency</h2>'
        '<p>Every task runs against a local <code>127.0.0.1</code> web app in <code>tools/bench/apps.py</code> using compact interactive outlines (<code>-i</code>), batched actions (<code>myarc batch</code>), native <code>console</code> / <code>network</code> / <code>viewport</code> commands, and <code>MYARC_MAX_INLINE_BYTES=4096</code> spooling for large payloads. Token estimates use <code>bytes / 4</code>.</p>'
        '<div class="bench-bars">'
        f'<div class="bench-bar-row"><span>myArc compact CLI / MCP</span><div class="bench-track"><div class="bench-fill" style="width:{myarc_pct}%"></div></div><strong>{myarc_tok:,} tok</strong></div>'
        f'<div class="bench-bar-row"><span>Raw page HTML baseline</span><div class="bench-track"><div class="bench-fill raw" style="width:100%"></div></div><span>{raw_tok:,} tok</span></div>'
        '</div>'
        '<div class="bench-table-wrap"><table class="bench-table">'
        '<thead><tr><th>Task</th><th>Result</th><th>Wall time</th><th>Raw HTML tok</th><th>myArc tok</th><th>Reduction</th></tr></thead>'
        f'<tbody>{"".join(task_rows)}</tbody></table></div>'
        '<div class="bench-note"><strong>Security boundary vs. full-profile automation:</strong> '
        'Unlike tools that attach to your primary browser profile and inherit banking, email, and work cookies by default, myArc runs agents inside an isolated Agent Space Profile plus explicit per-tab <em>Share with Agent</em> grants that revoke on click or quit.</div>'
        '</section>'
        '<section class="bench-section"><h2>2. Browser performance baseline</h2>'
        '<p>Measured on a fresh disposable profile launched in the background (<code>open -g</code>) without touching the active desktop session.</p>'
        '<div class="bench-table-wrap"><table class="bench-table">'
        '<thead><tr><th>Metric</th><th>Median</th><th>Details</th></tr></thead>'
        '<tbody>'
        f'<tr><td>Cold launch to first window</td><td><strong>{round(cold["median_ms"])} ms</strong></td><td>{cold["runs"]} runs: {", ".join(f"{round(x)} ms" for x in cold["samples_ms"])}</td></tr>'
        f'<tr><td>Settled idle (1 tab)</td><td><strong>{idle1["median_cpu_pct"]:.2f}% CPU</strong></td><td>{round(idle1["median_rss_mb"])} MB total RSS across browser + helpers</td></tr>'
        f'<tr><td>Settled idle (10 tabs)</td><td><strong>{idle10["median_cpu_pct"]:.2f}% CPU</strong></td><td>{round(idle10["median_rss_mb"])} MB total RSS across browser + helpers</td></tr>'
        '</tbody></table></div>'
        '</section>'
        '<section class="bench-section"><h2>3. Reproduce locally</h2>'
        '<p>Clone the repository and run the benchmark harness against your local build or installed app:</p>'
        '<pre class="bench-code">python3 tools/bench/run_all.py</pre>'
        '</section>'
        '<p class="bench-links">'
        '<a href="/docs/cli/">CLI reference</a>'
        '<a href="/docs/mcp/">MCP server</a>'
        '<a href="/docs/agents/">myArc and Agents</a>'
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
    print(f'Built benchmarks page: {results["summary"]["tasks_passed"]}/{results["summary"]["tasks_total"]} tasks, {results["summary"]["token_savings_pct"]:.1f}% token savings')
    return results
