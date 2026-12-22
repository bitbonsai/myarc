HTML: https://myarc.dev/benchmarks/

# myArc vs Ardia vs Chrome vs Zen vs Helium vs Dia

Measured on Apple M5 Pro (48 GB RAM, macOS 26.7.4, commit `15e60c3d`, 2026-12-22). Every number comes from scripts in `tools/bench/`; the Dia 10-tab row is marked where its onboarding gate prevented loading 10 tabs.

## 1\. Browser speed, memory, and idle efficiency

All six browsers were tested with warmed-once profiles, identical local pages on `127.0.0.1`, background launches (`open -g`), `/usr/bin/footprint` for private\+compressed memory, and a 25-second settle before 10-second `top` sampling. Lower is better.

| Metric | myArc | Ardia | Chrome 159 | Zen | Helium | Dia |
| --- | --- | --- | --- | --- | --- | --- |
| Cold launch → window (median of 5\) | **412.2 ms** (best) | 434.4 ms | 473.7 ms | 842.0 ms | 471.6 ms | 761.4 ms |
| Memory, 1 tab (`phys_footprint`) | **187.6 MiB** (best) | 341.4 MiB | 324.3 MiB | 1218.8 MiB | 373.0 MiB | 295.5 MiB |
| Memory, 10 tabs (`phys_footprint`) | 218.1 MiB | 138.9 MiB\* | 535.8 MiB | 2232.7 MiB | 641.4 MiB | 286.5 MiB† |
| Idle CPU, 1 tab settled | **0.2%** (best) | 0.8% | 1.4% | 31.4% | 1.0% | 3.4% |
| Idle CPU, 10 tabs settled | **0.2%** (best) | 1.8%\* | 3.9% | 1.9% | 0.8% | 2.6%† |
| Idle wakeups/s, 1 tab settled | **0.0/s** (best) | 1.9/s | 0.5/s | 0.2/s | 0.6/s | 0.3/s |
| Idle wakeups/s, 10 tabs settled | **0.1/s** (best) | 3.8/s\* | **0.1/s** (best) | 0.2/s | 0.7/s | 0.8/s† |

**\*Note on 10-tab dormancy \& discarding:** Both myArc (dormant background tabs on bulk open/restore \+ 30-minute Memory Saver) and Ardia (138.9 MiB, 1.8% CPU) avoid keeping all 10 inactive tabs eagerly loaded, whereas Chrome (535.8 MiB), Helium (641.4 MiB), and Zen (2232.7 MiB) load all 10 tabs up front.  
**†Note on Dia:** Dia requires signing in to a Dia account on a fresh profile before loading multi-tab sessions, so its 10-tab memory and CPU (286.5 MiB, 2.6%) are onboarding-screen readings, not 10 loaded tabs.

## 2\. CLI \& MCP payload efficiency

6/6 local web tasks passed with a median wall-clock time of 109 ms and 96.8% fewer payload tokens than raw page HTML using compact interactive outlines (`-i`), batched actions, native `console` / `network` / `viewport` commands, and `MYARC_MAX_INLINE_BYTES=4096` spooling.

| Task | Result | Wall time | Raw HTML tok | myArc tok | Reduction |
| --- | --- | --- | --- | --- | --- |
| Form validation (open -i \+ 5-step batch) | Pass | 435 ms | 352 | **103** | 70.7% |
| Sortable 40-row pricing table | Pass | 244 ms | 1,124 | **55** | 95.1% |
| Modal dialog confirmation flow | Pass | 129 ms | 262 | **50** | 80.9% |
| Console errors \+ failed API network inspection | Pass | 61 ms | 142 | **96** | 32.4% |
| Responsive 390x844 viewport check \+ reset | Pass | 84 ms | 190 | **41** | 78.4% |
| 48 KiB catalog page with automatic spooling | Pass | 89 ms | 10,596 | **61** | 99.4% |

**Isolation boundary:** myArc runs agents inside a dedicated Agent Space Profile rather than attaching to your main browsing profile. Banking, email, and work cookies stay isolated unless you explicitly share one tab via *Share with Agent*.

## 3\. Reproduce locally

Run both harnesses from the repository root:

```
python3 tools/bench/bench_browsers.py
python3 tools/bench/run_all.py
```

[CLI reference](https://myarc.dev/docs/cli/)[MCP server](https://myarc.dev/docs/mcp/)[Move from Arc](https://myarc.dev/from-arc/)[Download myArc](https://myarc.dev/download/)
