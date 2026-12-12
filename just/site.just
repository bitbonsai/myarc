set shell := ["bash", "-euo", "pipefail", "-c"]

root := justfile_directory()
python := root + "/.venv/bin/python"
post_publish_hook := env_var_or_default("MYARC_POST_PUBLISH_HOOK", env_var("HOME") + "/.config/myarc/post-site-publish.sh")

# List site recipes
[private]
default:
    @just --list site --unsorted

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

# Verify and publish the site (runs optional local post-publish hook if present)
publish: check
    cd "{{root}}" && {{python}} site/publish.py
    @if [ -x "{{post_publish_hook}}" ]; then "{{post_publish_hook}}" "{{root}}"; fi
