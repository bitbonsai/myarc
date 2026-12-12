# myArc developer, site, and release commands.
# Run `just` to list all recipes, or `just site`.

set shell := ["bash", "-euo", "pipefail", "-c"]

mod site 'just/site.just'

myarc_app := env_var_or_default("MYARC_DEV_APP", env_var("HOME") + "/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app")

# List all available recipes and modules
[private]
default:
    @just --list --list-submodules --unsorted --list-heading $'myArc commands:\n'

# Launch the local MyarcRelease build
dev:
    open "{{myarc_app}}"

# Launch local build (or a cached/released version) in an isolated sandbox profile
sandbox version="" *args:
    VERSION="{{version}}" bash tools/run_dev.sh {{args}}

# Install the latest packaged release build into /Applications/myArc.app
last:
    bash tools/install_latest.sh

# Check release readiness (commits, changelog, macOS + Linux build state) and estimate ETA
prep version="":
    bash tools/prep_release.sh "{{version}}"

# Cut a release for mac, linux, or both (env: DRY_RUN=1, SKIP_BUILD=1, ALLOW_STALE=1, NOTARIZE=0)
release target="both" version="":
    bash tools/release.sh "{{target}}" "{{version}}"
