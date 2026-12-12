# myArc developer, blog, and release commands.
# Run `just` to list all recipes.

set shell := ["bash", "-euo", "pipefail", "-c"]

python := ".venv/bin/python"
myarc_app := env_var_or_default("MYARC_DEV_APP", env_var("HOME") + "/.cache/myarc-m0/chromium/src/out/MyarcRelease/myArc.app")
mauriciowolff_dir := env_var_or_default("MAURICIOWOLFF_DIR", env_var("HOME") + "/bit/mauriciowolff.com")

# List all available recipes
default:
    @just --list

# Launch the local MyarcRelease build (same as `myarc-dev`)
dev:
    open "{{myarc_app}}"

# Launch the local MyarcRelease build in an isolated "myArc Dev" profile
dev-isolated *args:
    bash tools/run_dev.sh {{args}}

# Install the latest packaged release build into /Applications/myArc.app (same as `myarc-last`)
last:
    bash tools/install_latest.sh

# Build myarc.dev and run all site, SEO, and doc checks
blog-check:
    {{python}} site/build.py
    {{python}} -m unittest discover -s site -p '*_test.py'
    node --test site/gallery.test.mjs
    {{python}} site/check.py
    {{python}} site/check_seo.py
    python3 tools/check_docs.py

# Build site/ and serve it locally for previewing blog posts
blog-preview port="8765":
    {{python}} site/build.py
    @echo "Local:     http://127.0.0.1:{{port}}/blog/"
    @echo "Tailscale: tailscale serve --bg --https={{port}} http://127.0.0.1:{{port}}"
    python3 -m http.server {{port}} --bind 127.0.0.1 --directory site

# Verify and publish myarc.dev only (without syncing mauriciowolff.com)
site-publish: blog-check
    {{python}} site/publish.py

# Verify, publish myarc.dev, and sync + deploy the myArc series on mauriciowolff.com
blog-publish: site-publish
    @if [ ! -d "{{mauriciowolff_dir}}" ]; then \
        echo "mauriciowolff.com checkout not found at {{mauriciowolff_dir}} (set MAURICIOWOLFF_DIR)" >&2; \
        exit 1; \
    fi
    repo_root="$(pwd)"; \
    cd "{{mauriciowolff_dir}}"; \
    bun scripts/sync-myarc.ts "$repo_root"; \
    bun run check; \
    bun run test; \
    if [ -n "$(git status --porcelain public/blog/myarc src/content/blog)" ]; then \
        git add -A public/blog/myarc src/content/blog; \
        git commit -m "Sync myArc blog posts"; \
    fi; \
    bun ship

# Check release readiness (commits, changelog, macOS + Linux build state) and estimate ETA
prep version="":
    bash tools/prep_release.sh "{{version}}"

# Cut a release for mac, linux, or both (env: DRY_RUN=1, SKIP_BUILD=1, ALLOW_STALE=1, NOTARIZE=0)
release target="both" version="":
    bash tools/release.sh "{{target}}" "{{version}}"
