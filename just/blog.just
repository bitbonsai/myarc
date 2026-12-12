set shell := ["bash", "-euo", "pipefail", "-c"]

root := justfile_directory()
mauriciowolff_dir := env_var_or_default("MAURICIOWOLFF_DIR", env_var("HOME") + "/bit/mauriciowolff.com")

# List blog recipes
default:
    @just --list blog

# Sync published myArc posts to mauriciowolff.com, test, commit, and ship
sync:
    @if [ ! -d "{{mauriciowolff_dir}}" ]; then \
        echo "mauriciowolff.com checkout not found at {{mauriciowolff_dir}} (set MAURICIOWOLFF_DIR)" >&2; \
        exit 1; \
    fi
    cd "{{mauriciowolff_dir}}"; \
    bun scripts/sync-myarc.ts "{{root}}"; \
    bun run check; \
    bun run test; \
    if [ -n "$(git status --porcelain public/blog/myarc src/content/blog)" ]; then \
        git add -A public/blog/myarc src/content/blog; \
        git commit -m "Sync myArc blog posts"; \
    fi; \
    bun ship
