"""Build and publish only website artifacts, preserving unrelated repository work."""
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone
from pathlib import Path
import argparse
import base64
import hashlib
import json
import subprocess
import sys
import time
import urllib.error
import urllib.request

ROOT = Path(__file__).resolve().parent
REPO = 'bitbonsai/myarc'
BRANCH = 'gh-pages'
# Generated subtrees replaced whole on each publish, so removed pages disappear.
OWNED = ('arc', 'benchmarks', 'blog', 'changelog', 'cli', 'docs', 'from-arc', 'ipad', 'release-notes', 'screenshots', 'welcome')
IDENTITY = {'name': 'bitbonsai', 'email': '44185+bitbonsai@users.noreply.github.com'}


def artifacts(root):
    names = ('index.html', 'og-image.png', 'og-image.webp', 'product-window-light.webp', 'product-window-dark.webp', 'myarc-promo.mp4', 'myarc-promo-poster.webp', 'favicon.png', 'favicon.ico', 'robots.txt', 'sitemap.xml', 'index.md', 'download/index.html', 'download/index.md', 'download/release.json', 'llms.txt', 'llms-full.txt', 'appcast.xml')
    files = {'.nojekyll': b'', 'CNAME': b'myarc.dev\n'}
    paths = [root / name for name in names]
    for folder in OWNED:
        if not (root / folder / 'index.html').is_file():
            raise ValueError(f'Build the {folder} pages before publication')
        paths.extend(path for path in (root / folder).rglob('*') if path.is_file() or path.is_symlink())
    if len(paths) > 5000:
        raise ValueError('Website exceeds the 5,000-file deployment limit')
    for path in paths:
        if path.is_symlink():
            raise ValueError(f'Artifact cannot be a symlink: {path}')
        path.resolve().relative_to(root.resolve())
        files[path.relative_to(root).as_posix()] = path.read_bytes()
    return files


def blob_sha(data):
    return hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()


def wait_for_pages(api, sha, since, timeout=180, interval=3, sleep=time.sleep, clock=time.monotonic):
    """Block until GitHub Pages has built the push, so nothing requests a new file early.

    Cloudflare caches a 404 on a static file for minutes, so a request made
    before the build finishes hides the new file long after it is live. The
    builds API sometimes lists a finished build under the previous commit, so a
    build created after `since` (an aware datetime taken just before the push)
    counts as ours too.
    """
    start = clock()
    while clock() - start < timeout:
        build = api(f'repos/{REPO}/pages/builds/latest')
        created = datetime.fromisoformat(build.get('created_at', '1970-01-01T00:00:00Z').replace('Z', '+00:00'))
        if build.get('commit') == sha or created >= since:
            if build.get('status') == 'built':
                return clock() - start
            if build.get('status') == 'errored':
                raise RuntimeError('Pages build failed: ' + ((build.get('error') or {}).get('message') or 'no message'))
        sleep(interval)
    raise RuntimeError(f'Pages build for {sha[:7]} not finished after {timeout}s; check before requesting new files')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--skip-build', action='store_true', help='Skip build.py, check.py and check_seo.py when already built')
    args = parser.parse_args(argv)
    if not args.skip_build:
        subprocess.run([sys.executable, str(ROOT / 'build.py')], check=True)
        subprocess.run([sys.executable, str(ROOT / 'check.py')], check=True)
        subprocess.run([sys.executable, str(ROOT / 'check_seo.py')], check=True)
    files = artifacts(ROOT)
    token = subprocess.check_output(['env', '-u', 'GH_TOKEN', '-u', 'GITHUB_TOKEN', 'gh', 'auth', 'token', '--hostname', 'github.com', '--user', 'bitbonsai'], text=True).strip()

    def api(path, method='GET', body=None):
        request = urllib.request.Request('https://api.github.com/' + path,
            data=None if body is None else json.dumps(body).encode(), method=method,
            headers={'Authorization': 'Bearer ' + token, 'Accept': 'application/vnd.github+json',
                     'Content-Type': 'application/json', 'X-GitHub-Api-Version': '2022-11-28',
                     'User-Agent': 'myArc-site-publisher'})
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                raw = response.read()
                return json.loads(raw) if raw else None
        except urllib.error.HTTPError as error:
            try:
                message = json.load(error).get('message', error.reason)
            except (ValueError, AttributeError):
                message = error.reason
            raise RuntimeError(f'{method} {path}: HTTP {error.code}: {message}') from None

    with ThreadPoolExecutor(max_workers=8) as pool:
        user_f = pool.submit(api, 'user')
        repo_f = pool.submit(api, 'repos/' + REPO)
        pages_f = pool.submit(api, f'repos/{REPO}/pages')
        ref_f = pool.submit(api, f'repos/{REPO}/git/ref/heads/{BRANCH}')
        if user_f.result()['login'] != 'bitbonsai':
            raise ValueError('Publication requires the bitbonsai GitHub identity')
        repo = repo_f.result()
        if repo['visibility'] != 'public' or not repo['permissions'].get('push'):
            raise ValueError('Expected the public myArc repository with push access')
        pages = pages_f.result()
        if pages.get('cname') != 'myarc.dev' or not pages.get('https_enforced') or pages.get('source') != {'branch': BRANCH, 'path': '/'}:
            raise ValueError('Pages domain, HTTPS or source changed; review before publishing')
        parent = ref_f.result()['object']['sha']
        base = api(f'repos/{REPO}/git/commits/{parent}')['tree']['sha']
        previous = api(f'repos/{REPO}/git/trees/{base}?recursive=1')
        if previous.get('truncated'):
            raise ValueError('Remote artifact tree is truncated; publication stopped')
        known = {entry['path']: entry['sha'] for entry in previous['tree'] if entry['type'] == 'blob'}
        shas = {name: blob_sha(data) for name, data in files.items()}
        changed = [(name, files[name]) for name in sorted(files) if known.get(name) != shas[name]]
        if changed:
            def upload_blob(item):
                name, data = item
                return name, api(f'repos/{REPO}/git/blobs', 'POST', {'content': base64.b64encode(data).decode('ascii'), 'encoding': 'base64'})['sha']
            for name, uploaded_sha in pool.map(upload_blob, changed):
                shas[name] = uploaded_sha
        entries = []
        owned = {folder: [] for folder in OWNED}
        for name in sorted(files):
            entry = {'path': name, 'mode': '100644', 'type': 'blob', 'sha': shas[name]}
            folder, _, rest = name.partition('/')
            if folder in owned and rest:
                owned[folder].append(dict(entry, path=rest))
            else:
                entries.append(entry)
        # Replace the owned subtrees so unpublished posts, removed docs and removed screenshots disappear.
        def post_tree(item):
            folder, tree_entries = item
            return folder, api(f'repos/{REPO}/git/trees', 'POST', {'tree': tree_entries})['sha']
        for folder, sha in pool.map(post_tree, owned.items()):
            entries.append({'path': folder, 'mode': '040000', 'type': 'tree', 'sha': sha})
    tree = api(f'repos/{REPO}/git/trees', 'POST', {'base_tree': base, 'tree': entries})['sha']
    if tree == base:
        print('Website artifacts already match the deployment branch')
        return
    commit = api(f'repos/{REPO}/git/commits', 'POST', {'message': 'Publish myArc website and progress journal', 'tree': tree, 'parents': [parent], 'author': IDENTITY, 'committer': IDENTITY})
    # A few seconds of slack for clock differences with GitHub.
    pushed = datetime.now(timezone.utc) - timedelta(seconds=10)
    api(f'repos/{REPO}/git/refs/heads/{BRANCH}', 'PATCH', {'sha': commit['sha'], 'force': False})
    receipt = {'commit': commit['sha'], 'branch': BRANCH, 'url': 'https://myarc.dev/', 'artifacts': sorted(files)}
    (ROOT / '.publish-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(json.dumps(receipt, indent=2))
    print(f'Live on {receipt["url"]} after {wait_for_pages(api, commit["sha"], pushed):.0f}s')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, RuntimeError, OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(f'Publication failed: {error}') from None
