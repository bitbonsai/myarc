HTML: https://myarc.dev/benchmarks/

# Benchmarks

Reproducible CLI/MCP payload efficiency and browser performance baselines measured on Apple M5 Pro (48 GB RAM, macOS 26.7.4, commit `c7825772`, 2026-12-22).

96.8%Payload token reduction across 6 tasks

109 msMedian wall-clock per task (6/6 pass)

861 msCold launch to first window (median of 3\)

1.0%Settled idle CPU, 1 tab (1.0% at 10 tabs)

## 1\. CLI \& MCP payload efficiency

Every task runs against a local `127.0.0.1` web app in `tools/bench/apps.py` using compact interactive outlines (`-i`), batched actions (`myarc batch`), native `console` / `network` / `viewport` commands, and `MYARC_MAX_INLINE_BYTES=4096` spooling for large payloads. Token estimates use `bytes / 4`.

myArc compact CLI / MCP**406 tok**

Raw page HTML baseline12,666 tok

| Task | Result | Wall time | Raw HTML tok | myArc tok | Reduction |
| --- | --- | --- | --- | --- | --- |
| Form validation (open -i \+ 5-step batch) | Pass | 435 ms | 352 | **103** | 70.7% |
| Sortable 40-row pricing table | Pass | 244 ms | 1,124 | **55** | 95.1% |
| Modal dialog confirmation flow | Pass | 129 ms | 262 | **50** | 80.9% |
| Console errors \+ failed API network inspection | Pass | 61 ms | 142 | **96** | 32.4% |
| Responsive 390x844 viewport check \+ reset | Pass | 84 ms | 190 | **41** | 78.4% |
| 48 KiB catalog page with automatic spooling | Pass | 89 ms | 10,596 | **61** | 99.4% |

**Security boundary vs. full-profile automation:** Unlike tools that attach to your primary browser profile and inherit banking, email, and work cookies by default, myArc runs agents inside an isolated Agent Space Profile plus explicit per-tab *Share with Agent* grants that revoke on click or quit.

## 2\. Browser performance baseline

Measured on a fresh disposable profile launched in the background (`open -g`) without touching the active desktop session.

| Metric | Median | Details |
| --- | --- | --- |
| Cold launch to first window | **861 ms** | 3 runs: 824 ms, 864 ms, 861 ms |
| Settled idle (1 tab) | **1.00% CPU** | 1488 MB total RSS across browser \+ helpers |
| Settled idle (10 tabs) | **1.00% CPU** | 2499 MB total RSS across browser \+ helpers |

## 3\. Reproduce locally

Clone the repository and run the benchmark harness against your local build or installed app:

```
python3 tools/bench/run_all.py
```

[CLI reference](https://myarc.dev/docs/cli/)[MCP server](https://myarc.dev/docs/mcp/)[myArc and Agents](https://myarc.dev/docs/agents/)[Download myArc](https://myarc.dev/download/)
