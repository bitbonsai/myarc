set shell := ["bash", "-euo", "pipefail", "-c"]

root := justfile_directory()
mauriciowolff_dir := env_var_or_default("MAURICIOWOLFF_DIR", env_var("HOME") + "/bit/mauriciowolff.com")

# List blog recipes
default:
    @just --list blog

# Build and run all site, blog, SEO, and doc checks
check:
    @just --justfile "{{root}}/justfile" site check

# Build site/ and serve it locally for previewing blog posts
preview port="8765":
    @just --justfile "{{root}}/justfile" site preview "{{port}}"

# Publish myarc.dev and sync + deploy the myArc series on mauriciowolff.com
publish:
    @just --justfile "{{root}}/justfile" site publish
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
