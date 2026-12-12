# myArc developer, site/blog, and release commands.
# Run `just` to list all recipes, or `just site` / `just blog`.

set shell := ["bash", "-euo", "pipefail", "-c"]

mod site 'just/site.just'
mod blog 'just/blog.just'

myarc_app := env_var_or_default("MYARC_DEV_APP", env_var("HOME") + "/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app")

# List all available recipes and modules
default:
    @just --list

# Launch the local MyarcRelease build
dev:
    open "{{myarc_app}}"

# Launch the local MyarcRelease build in an isolated "myArc Dev" profile
dev-isolated *args:
    bash tools/run_dev.sh {{args}}

# Install the latest packaged release build into /Applications/myArc.app
last:
    bash tools/install_latest.sh

# Check release readiness (commits, changelog, macOS + Linux build state) and estimate ETA
prep version="":
    bash tools/prep_release.sh "{{version}}"

# Cut a release for mac, linux, or both (env: DRY_RUN=1, SKIP_BUILD=1, ALLOW_STALE=1, NOTARIZE=0)
release target="both" version="":
    bash tools/release.sh "{{target}}" "{{version}}"
