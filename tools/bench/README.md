# myArc CLI/MCP & Browser Performance Benchmarks

Reproducible local benchmarks measuring:

1. **Agent payload efficiency & latency** across 6 self-contained local web apps (`apps.py`):
   - `form_validation`: `myarc open -i` + 5-step `myarc batch`
   - `sortable_table`: 40-row table with compact interactive outline (`-i`) + sort click
   - `modal_flow`: modal confirmation dialog flow
   - `console_network_debug`: `myarc console --level error` + `myarc network --errors-only`
   - `responsive_viewport`: `myarc viewport 390x844 --scale 2` + snapshot + `reset`
   - `large_catalog_spool`: 48 KiB JSON catalog page with `MYARC_MAX_INLINE_BYTES=4096`
2. **Browser performance baseline** on a disposable profile launched in the background (`open -g`):
   - Cold launch to first window on screen (3 runs, median ms)
   - Settled idle CPU % and RSS across the process tree (1 tab and 10 tabs)

## Run locally

```sh
/usr/bin/lockf -k /tmp/myarc-build.lock python3 tools/bench/run_all.py
```

Override paths if needed:

```sh
MYARC_APP="/Applications/myArc.app" MYARC_CLI="/Applications/myArc.app/Contents/Helpers/myarc" python3 tools/bench/run_all.py
```

Results are written to `tools/bench/results-macos.json` with hardware, OS, commit SHA, and per-task pass/fail and timing numbers.
