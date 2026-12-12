set shell := ["bash", "-euo", "pipefail", "-c"]

root := justfile_directory()
python := root + "/.venv/bin/python"

# List site recipes
default:
    @just --list site

# Build myarc.dev and run all site, SEO, gallery, and doc checks
check:
    cd "{{root}}" && {{python}} site/build.py
    cd "{{root}}" && {{python}} -m unittest discover -s site -p '*_test.py'
    cd "{{root}}" && node --test site/gallery.test.mjs
    cd "{{root}}" && {{python}} site/check.py
    cd "{{root}}" && {{python}} site/check_seo.py
    cd "{{root}}" && python3 tools/check_docs.py

# Build site/ and serve it locally (homepage + /blog/)
preview port="8765":
    cd "{{root}}" && {{python}} site/build.py
    @echo "Site:      http://127.0.0.1:{{port}}/"
    @echo "Blog:      http://127.0.0.1:{{port}}/blog/"
    @echo "Tailscale: tailscale serve --bg --https={{port}} http://127.0.0.1:{{port}}"
    cd "{{root}}" && python3 -m http.server {{port}} --bind 127.0.0.1 --directory site

# Verify and publish myarc.dev only (without syncing mauriciowolff.com)
publish: check
    cd "{{root}}" && {{python}} site/publish.py
