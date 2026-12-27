"""Build the downloads page and release notes from site/release.json."""
from datetime import date, datetime, timezone
from email.utils import format_datetime
from html import escape
from xml.sax.saxutils import quoteattr
from pathlib import Path
import json
import re

from blog import page_shell

URL = 'https://myarc.dev/download/'
REPO = 'https://github.com/bitbonsai/myarc'
KEYS = {'published', 'version', 'date', 'dmg_url', 'size_bytes', 'sha256', 'release_url', 'min_macos', 'proprietary_codecs'}
# Present from the first release with Sparkle, whose appcast needs the DMG's
# EdDSA signature from tools/package_release.sh.
OPTIONAL = {'ed_signature', 'linux'}
DEFAULTS = {'release_url': REPO + '/releases', 'min_macos': '15', 'proprietary_codecs': False}
LINUX_KEYS = {'tarball_url', 'sha256', 'aur_published'}
# Distro packages, each an asset URL plus its SHA-256; present only after a public upload.
LINUX_OPTIONAL = {
    'version',
    'arch_pkg_url', 'arch_pkg_sha256',
    'deb_url', 'deb_sha256',
    'rpm_url', 'rpm_sha256',
    'arm64_tarball_url', 'arm64_tarball_sha256',
    'arm64_arch_pkg_url', 'arm64_arch_pkg_sha256',
    'arm64_deb_url', 'arm64_deb_sha256',
    'arm64_rpm_url', 'arm64_rpm_sha256',
}
TITLE = 'myArc 1.0'
STATUS = 'myArc 1.0 on Chromium 159. Chromium security fixes arrive with the next release.'
LEDE = "Arc's workflow on Chromium with ungoogled-chromium privacy patches and Chrome extensions intact."
SUMMARY = 'Download myArc 1.0: Arc-style browsing on Chromium with ungoogled-chromium privacy patches. macOS and Linux downloads. Bonsai Browser for iPadOS on Public TestFlight. Windows coming soon.'
APP = '/Applications/myArc.app'

PROMISES = [
    'No account or sign-in',
    'Ad blocking on, AI off by default',
    'Imports your Arc Spaces',
    'GPL-3.0, data stays on your machine',
]

CHECK_ICON = (
    '<svg class="dl-check" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" '
    'stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" focusable="false">'
    '<path d="M3.5 8.5l3 3 6-6.5"/></svg>'
)

HIGHLIGHTS = [
    ('Spaces and Profiles', 'Glass sidebar, shared Favorites, pinned tabs and folders.'),
    ('Command bar', 'Press ⌘L or ⌘T to open sites, run actions or switch Spaces.'),
    ('Peek and Split View', 'Open a link in a card over the page, or put two tabs side by side.'),
    ('Little Arc', 'Links from other apps open in a small window, or press ⌥⌘N anywhere.'),
    ('Import from Arc', 'Bring over Spaces, folders and pinned tabs in Arc\'s order.'),
    ('Ad blocking and agents', 'uBlock Origin Lite built in, plus opt-in CLI and MCP control.'),
]

DOWNLOAD_ICON = (
    '<svg class="dl-icon" viewBox="0 0 20 20" fill="none" stroke="currentColor" stroke-width="2" '
    'stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" focusable="false">'
    '<path d="M10 3.5v9.5m0 0l-3.75-3.75M10 13l3.75-3.75M4 16.5h12"/></svg>'
)

CHEVRON_ICON = (
    '<svg class="dl-chevron" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.75" '
    'stroke-linecap="round" stroke-linejoin="round" aria-hidden="true" focusable="false">'
    '<path d="M4.5 6.25L8 9.75l3.5-3.5"/></svg>'
)


def read_release(root):
    """Return the validated release when it is published, else None."""
    path = Path(root) / 'release.json'
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text())
    except json.JSONDecodeError:
        raise ValueError('release.json is not valid JSON') from None
    if not isinstance(data, dict) or not KEYS <= set(data) <= KEYS | OPTIONAL:
        raise ValueError('release.json needs exactly: ' + ', '.join(sorted(KEYS)) + ', and optionally ed_signature or linux')
    if type(data['published']) is not bool:
        raise ValueError('release.json: published must be true or false')
    if not data['published']:
        return None
    validate(data)
    return data


def validate(data):
    for key in ('version', 'date', 'dmg_url', 'sha256', 'release_url', 'min_macos'):
        if not isinstance(data[key], str) or not data[key].strip():
            raise ValueError(f'release.json: {key} is required when published')
    try:
        date.fromisoformat(data['date'])
    except ValueError:
        raise ValueError('release.json: date must be YYYY-MM-DD') from None
    if not data['dmg_url'].startswith(REPO + '/releases/download/') or not data['dmg_url'].endswith('.dmg') or re.search(r'[\s"<>]', data['dmg_url']):
        raise ValueError(f'release.json: dmg_url must be a .dmg asset under {REPO}/releases/download/')
    if not data['release_url'].startswith(REPO + '/releases') or re.search(r'[\s"<>]', data['release_url']):
        raise ValueError(f'release.json: release_url must be under {REPO}/releases')
    if not re.fullmatch(r'[0-9a-f]{64}', data['sha256']):
        raise ValueError('release.json: sha256 must be 64 lowercase hex characters')
    if type(data['size_bytes']) is not int or data['size_bytes'] <= 0:
        raise ValueError('release.json: size_bytes must be a positive integer')
    if not re.fullmatch(r'\d+(\.\d+)*', data['min_macos']):
        raise ValueError('release.json: min_macos must look like 26 or 26.1')
    if type(data['proprietary_codecs']) is not bool:
        raise ValueError('release.json: proprietary_codecs must be true or false')
    if 'linux' in data:
        linux = data['linux']
        if not isinstance(linux, dict) or not LINUX_KEYS <= set(linux) <= LINUX_KEYS | LINUX_OPTIONAL:
            raise ValueError('release.json: linux needs tarball_url, sha256 and aur_published, and optionally arch_pkg_url + arch_pkg_sha256, deb_url + deb_sha256, or rpm_url + rpm_sha256')
        if not isinstance(linux['tarball_url'], str) or not re.fullmatch(
                re.escape(REPO) + r'/releases/download/[A-Za-z0-9._-]+/myArc-[0-9.]+-linux-x86_64\.tar\.xz', linux['tarball_url']):
            raise ValueError('release.json: linux.tarball_url must be a Linux GitHub release tarball')
        if not isinstance(linux['sha256'], str) or not re.fullmatch(r'[0-9a-f]{64}', linux['sha256']):
            raise ValueError('release.json: linux.sha256 must be 64 lowercase hex characters')
        if type(linux['aur_published']) is not bool:
            raise ValueError('release.json: linux.aur_published must be true or false')
        for key, suffix in (('arch_pkg_url', '.pkg.tar.zst'), ('deb_url', '.deb'), ('rpm_url', '.rpm'),
                            ('arm64_tarball_url', '.tar.xz'), ('arm64_arch_pkg_url', '.pkg.tar.zst'),
                            ('arm64_deb_url', '.deb'), ('arm64_rpm_url', '.rpm')):
            digest = key.replace('url', 'sha256')
            if (key in linux) != (digest in linux):
                raise ValueError(f'release.json: linux.{key} and linux.{digest} go together')
            if key in linux:
                if not isinstance(linux[key], str) or not re.fullmatch(
                        re.escape(REPO) + r'/releases/download/[A-Za-z0-9._-]+/[A-Za-z0-9._-]+' + re.escape(suffix), linux[key]):
                    raise ValueError(f'release.json: linux.{key} must be a {suffix} asset under {REPO}/releases/download/')
                if not isinstance(linux[digest], str) or not re.fullmatch(r'[0-9a-f]{64}', linux[digest]):
                    raise ValueError(f'release.json: linux.{digest} must be 64 lowercase hex characters')
    if 'ed_signature' in data:
        if not re.fullmatch(r'[A-Za-z0-9+/]{86}==', str(data['ed_signature'])):
            raise ValueError('release.json: ed_signature must be the 88-character output of sign_update -p')
        bundle_version(data['version'])


def is_semver(version):
    match = re.fullmatch(r'(\d+)\.(\d+)\.(\d+)', version)
    return bool(match and int(match[1]) < 2000)


def bundle_version(version):
    """Return the CFBundleVersion tools/package_release.sh writes for a release label."""
    match = re.fullmatch(r'(\d{4})\.(\d{2})\.(\d{2})(?:\.(\d+))?', version)
    if match:
        return f'{match[1]}{match[2]}{match[3]}.{match[4] or 0}'
    sem = re.fullmatch(r'(\d+)\.(\d+)\.(\d+)', version)
    if sem:
        major, minor, patch = int(sem[1]), int(sem[2]), int(sem[3])
        if major < 2000 and minor < 100 and patch < 100:
            return str(20270000 + major * 10000 + minor * 100 + patch)
    raise ValueError('release.json: version must be SemVer X.Y.Z or CalVer YYYY.MM.DD(.N) for an update')


def appcast(release):
    """Sparkle appcast with the published release, or an empty feed before one is signed."""
    item = ''
    if release and 'ed_signature' in release:
        day = date.fromisoformat(release['date'])
        published = format_datetime(datetime(day.year, day.month, day.day, tzinfo=timezone.utc))
        item = f"""    <item>
      <title>myArc {escape(release['version'])}</title>
      <pubDate>{published}</pubDate>
      <link>{escape(release['release_url'])}</link>
      <sparkle:version>{bundle_version(release['version'])}</sparkle:version>
      <sparkle:shortVersionString>{escape(release['version'])}</sparkle:shortVersionString>
      <sparkle:minimumSystemVersion>{escape(release['min_macos'])}</sparkle:minimumSystemVersion>
      <enclosure url={quoteattr(release['dmg_url'])} length="{release['size_bytes']}" type="application/octet-stream" sparkle:edSignature={quoteattr(release['ed_signature'])}/>
    </item>
"""
    return f"""<?xml version="1.0" encoding="utf-8"?>
<rss version="2.0" xmlns:sparkle="http://www.andymatuschak.org/xml-namespaces/sparkle">
  <channel>
    <title>myArc</title>
    <link>https://myarc.dev/appcast.xml</link>
{item}  </channel>
</rss>
"""


def facts(release):
    day = date.fromisoformat(release['date'])
    return {'Version': release['version'], 'Date': f'{day:%B} {day.day}, {day.year}', 'Size': f'{release["size_bytes"] / 1e6:.1f} MB', 'SHA-256': release['sha256']}


def requirements(release):
    minimum = (release or DEFAULTS)['min_macos']
    return ['An Apple silicon Mac. Intel Macs are not supported.',
            f'macOS {minimum} or later. Liquid Glass and continuous window corners require macOS 26; macOS 15 uses the standard sidebar material.']


def codecs(release):
    if (release or DEFAULTS)['proprietary_codecs']:
        return 'H.264 and AAC are included, so most other web video plays.'
    return 'H.264 and AAC are not included, so some web video will not play.'


def limitations(release):
    return ['Built on Chromium 159 (159.0.8154.58).',
            'myArc checks for a new release once a day and asks before installing it, and Check for Updates… in the myArc menu checks right away. myArc gets no separate security updates between releases.' if 'ed_signature' in (release or {}) else 'No automatic updates and no security updates. Install each new release by hand.',
            'Builds are signed with an Apple Developer ID that later builds keep. macOS may ask once for your login password so it can read the saved-data key; choose Always Allow, and newer builds stop asking.',
            'Recent tabs and navigation can be lost after a crash or force quit.',
            'Saved-password and credential guarantees are not verified yet.',
            'RAR downloads are not scanned by Safe Browsing, because the UnRAR license conflicts with GPL-3.0.',
            'No Widevine, so Netflix, Spotify and Disney+ will not play.',
            codecs(release),
            'myArc is an independent project, not affiliated with Arc or The Browser Company.']


def first_launch(release):
    name = release['dmg_url'].rsplit('/', 1)[1]
    return [('Check the download against the SHA-256 listed with it. The two values must match.', f'shasum -a 256 ~/Downloads/{name}'),
            ('Open the DMG and drag myArc to Applications.', None),
            ('Open myArc. Apple has notarized each build, so macOS only asks once whether to open an app downloaded from the internet. Choose Open.', None)]


def release_notes(release):
    name = release['dmg_url'].rsplit('/', 1)[1]
    shown = facts(release)
    out = [f'# myArc 1.0 ({release["version"]})', '', STATUS, '', '## Download', '',
           f'- File: `{name}` ({shown["Size"]})',
           f'- Released: {shown["Date"]}',
           f'- SHA-256: `{release["sha256"]}`', '']
    out += ['## Requirements', ''] + [f'- {line}' for line in requirements(release)]
    out += ['', '## First launch', '']
    for number, (text, code) in enumerate(first_launch(release), 1):
        out.append(f'{number}. {text}')
        if code:
            out += ['', '   ```sh', f'   {code}', '   ```', '']
    out += ['', '## Known limitations', ''] + [f'- {line}' for line in limitations(release)]
    out += ['', f'Full notes and what works today: {URL}', f'Report problems: {REPO}/issues', '']
    return '\n'.join(out)


def _keys(text):
    return re.sub(r'[⌘⌃⌥⇧]+[A-Z0-9=–→-]+', lambda match: f'<kbd>{match[0]}</kbd>', escape(text))


def _caveats(release):
    updates = (
        'Checks for updates daily on macOS, and notifies you in-app on Linux.'
        if release and release.get('ed_signature')
        else 'Install each new release from GitHub releases.'
    )
    return [
        ('Chromium 159', updates),
        ('Media playback', f'No Widevine, so Netflix, Spotify and Disney+ will not play. {codecs(release)}'),
    ]


LINUX_HELP = 'Pick your distro package below (x86_64 & ARM64). myArc notifies you in-app when a new release is available.'


# macOS first, so a visitor without JavaScript gets the working download. OS_SCRIPT promotes
# iPadOS or Linux visitors' own button ahead of it at load time.
OS_SCRIPT = """<script>
  (() => {
    const ua = navigator.userAgent || ''
    const platform = navigator.userAgentData?.platform || navigator.platform || ua
    const isIpad = /iPad/i.test(ua) || (/Mac/i.test(platform) && navigator.maxTouchPoints > 1)
    if (isIpad) {
      document.querySelectorAll('[data-os="ipados"]').forEach((ipad) => {
        const scope = ipad.closest('.cta, .dl-ctas')
        const mac = scope && scope.querySelector('[data-os="macos"]')
        if (!mac) return
        mac.removeAttribute('data-primary')
        ipad.setAttribute('data-primary', '')
        if (ipad.parentElement !== mac.parentElement) {
          ipad.classList.add('button', 'os-cta')
          ipad.classList.remove('cta-platform-btn')
        }
        mac.parentElement.insertBefore(ipad, mac)
      })
      return
    }
    if (!/linux/i.test(platform) || /android/i.test(ua)) return
    document.querySelectorAll('[data-os="linux"]').forEach((linux) => {
      const mac = linux.parentElement && linux.parentElement.querySelector('[data-os="macos"]')
      if (!mac) return
      mac.removeAttribute('data-primary')
      linux.setAttribute('data-primary', '')
      mac.parentElement.insertBefore(linux, mac)
    })
  })()
</script>"""


def os_ctas(macos, linux, icon=''):
    """The two platform buttons; data-primary marks the solid blue CTA, the other renders as ghost."""
    return ''.join(
        f'<a class="button os-cta" data-os="{name}"{primary} href="{escape(href, quote=True)}">{icon}Download for {label}</a>'
        for name, label, href, primary in (('macos', 'macOS', macos, ' data-primary'), ('linux', 'Linux', linux, ''))
    )


def _copy_block(command):
    return (f'<div class="dl-cmd"><pre><code>{escape(command)}</code></pre>'
            f'<button type="button" class="dl-copy" data-copy="{escape(command, quote=True)}">Copy</button></div>')


def _linux_block(slug, title, body, badge=''):
    pill = f'<span class="dl-distro-badge">{escape(badge)}</span>' if badge else ''
    return (
        f'<article class="dl-asset" id="linux-{escape(slug, quote=True)}">'
        f'<div class="dl-asset-head"><h3>{escape(title)}</h3>{pill}</div>'
        f'{body}</article>'
    )


def _linux_toc(items):
    links = ''.join(f'<a href="#linux-{escape(slug, quote=True)}">{escape(label)}</a>' for slug, label in items)
    return f'<nav class="dl-linux-toc" aria-label="Jump to Linux package"><span class="dl-toc-label">Jump to</span>{links}</nav>'


def _linux_asset(url, digest, command, note='', arch=''):
    """Download link, one install command and collapsible SHA-256 for one Linux asset."""
    name = url.rsplit('/', 1)[1]
    arch_key = 'arm64' if arch.lower().startswith('arm') else 'x86_64' if arch else ''
    arch_attr = f' data-arch="{arch_key}"' if arch_key else ''
    arch_tag = f'<span class="dl-arch-tag">{escape(arch)}</span>' if arch else ''
    return (
        f'<div class="dl-variant"{arch_attr}>'
        f'<div class="dl-variant-head">{arch_tag}<a class="dl-variant-link" href="{escape(url, quote=True)}">Download {escape(name)}</a></div>'
        + (f'<p class="dl-variant-note">{escape(note.lstrip(", "))}</p>' if note else '')
        + _copy_block(command)
        + '<details class="dl-asset-verify">'
        + f'<summary><span>SHA-256 checksum</span>{CHEVRON_ICON}</summary>'
        + f'<p class="dl-asset-hash">SHA-256 <code>{escape(digest)}</code></p>'
        + '</details>'
        + '</div>'
    )


def _linux_panel(body, subtitle='Arch · Debian / Ubuntu · Fedora / openSUSE · Tarball', arches='x86_64 & ARM64'):
    arch_pill = f'<span class="dl-pill">{escape(arches)}</span>' if arches else ''
    return (
        '<section class="dl-section dl-panel dl-linux-panel" id="linux" aria-labelledby="linux-title">'
        '<details class="dl-linux-details">'
        '<summary>'
        '<div class="dl-linux-title-wrap">'
        f'<h2 id="linux-title">Linux</h2>{arch_pill}'
        f'<p class="dl-linux-sub">{escape(subtitle)}</p>'
        '</div>'
        f'<span class="dl-linux-toggle"><span class="dl-toggle-closed">Choose package</span><span class="dl-toggle-open">Hide packages</span>{CHEVRON_ICON}</span>'
        '</summary>'
        f'<div class="dl-linux-body">{body}</div>'
        '</details>'
        '</section>'
    )


def linux_section(linux):
    """Per-distro install steps for the published Linux assets, or a pointer to GitHub before they exist."""
    if not linux:
        body = (
            '<p class="dl-linux-help">Linux packaging is ready for testing. Binaries have not been published yet; check GitHub for Linux releases.</p>'
            f'<a class="button" href="{REPO}/releases?q=linux">{DOWNLOAD_ICON}Linux releases on GitHub</a>'
            '<p class="dl-linux-note">After myarc-bin is published to the AUR, install on Arch Linux with:</p>'
            f'{_copy_block("yay -S myarc-bin")}'
            f'<p class="dl-linux-help">{escape(LINUX_HELP)}</p>'
        )
        return _linux_panel(body, 'GitHub releases', '')
    if linux.get('arch_pkg_url'):
        x64_file = linux['arch_pkg_url'].rsplit('/', 1)[-1]
        arch = _linux_asset(linux['arch_pkg_url'], linux['arch_pkg_sha256'],
                            f'curl -fLO {linux["arch_pkg_url"]} && sudo pacman -U ./{x64_file}',
                            'Download and install with pacman:', 'x86_64')
        if linux.get('arm64_arch_pkg_url'):
            arm_file = linux['arm64_arch_pkg_url'].rsplit('/', 1)[-1]
            arch += _linux_asset(linux['arm64_arch_pkg_url'], linux['arm64_arch_pkg_sha256'],
                                 f'curl -fLO {linux["arm64_arch_pkg_url"]} && sudo pacman -U ./{arm_file}',
                                 'Download and install with pacman:', 'ARM64')
        else:
            arch += '<div class="dl-variant" data-arch="arm64"><p class="dl-linux-note">No ARM64 Arch package yet — use the <a href="#linux-tar">ARM64 tarball below</a>.</p></div>'
    else:
        arch = '<p class="dl-linux-note">The Arch package is not published yet. Use the tarball below.</p>'
    if linux['aur_published']:
        arch += '<p class="dl-linux-note">Or install myarc-bin from the AUR:</p>' + _copy_block('yay -S myarc-bin')
    if linux.get('deb_url'):
        deb_file = linux['deb_url'].rsplit('/', 1)[1]
        deb = _linux_asset(linux['deb_url'], linux['deb_sha256'],
                           f'curl -fLO {linux["deb_url"]} && sudo apt install ./{deb_file}',
                           'Download and install with apt:', 'x86_64')
        if linux.get('arm64_deb_url'):
            arm_deb_file = linux['arm64_deb_url'].rsplit('/', 1)[1]
            deb += _linux_asset(linux['arm64_deb_url'], linux['arm64_deb_sha256'],
                                f'curl -fLO {linux["arm64_deb_url"]} && sudo apt install ./{arm_deb_file}',
                                'Download and install with apt:', 'ARM64')
    else:
        deb = '<p class="dl-linux-note">The .deb package is not published yet. Use the tarball below.</p>'
    tarball = linux['tarball_url']
    name = tarball.rsplit('/', 1)[1]
    other = _linux_asset(tarball, linux['sha256'],
                         f'curl -fLO {tarball} && tar -xf {name} && ./{name[:-len(".tar.xz")]}/myarc',
                         'Download, extract and run:', 'x86_64')
    if linux.get('arm64_tarball_url'):
        arm_tarball = linux['arm64_tarball_url']
        arm_name = arm_tarball.rsplit('/', 1)[1]
        other += _linux_asset(arm_tarball, linux['arm64_tarball_sha256'],
                              f'curl -fLO {arm_tarball} && tar -xf {arm_name} && ./{arm_name[:-len(".tar.xz")]}/myarc',
                              'Download, extract and run:', 'ARM64')
    blocks = [('arch', 'Arch / Omarchy', 'Arch Linux / Omarchy', '.pkg.tar.zst', arch),
              ('deb', 'Debian / Ubuntu', 'Debian / Ubuntu', '.deb', deb)]
    if linux.get('rpm_url'):
        rpm_name = linux['rpm_url'].rsplit('/', 1)[1]
        rpm = _linux_asset(linux['rpm_url'], linux['rpm_sha256'],
                           f'curl -fLO {linux["rpm_url"]} && sudo dnf install ./{rpm_name}',
                           'Download and install with dnf or zypper:', 'x86_64')
        if linux.get('arm64_rpm_url'):
            arm_rpm = linux['arm64_rpm_url'].rsplit('/', 1)[1]
            rpm += _linux_asset(linux['arm64_rpm_url'], linux['arm64_rpm_sha256'],
                                f'curl -fLO {linux["arm64_rpm_url"]} && sudo dnf install ./{arm_rpm}',
                                'Download and install with dnf or zypper:', 'ARM64')
        blocks.append(('rpm', 'Fedora / openSUSE', 'Fedora / openSUSE', '.rpm', rpm))
    blocks.append(('tar', 'Other distros', 'Other Linux distros', '.tar.xz', other))
    toc = _linux_toc([(slug, short) for slug, short, _, _, _ in blocks])
    subtitle = ' · '.join(short for _, short, _, _, _ in blocks)
    has_arm64 = any(linux.get(k) for k in ('arm64_tarball_url', 'arm64_arch_pkg_url', 'arm64_deb_url', 'arm64_rpm_url'))
    arches = 'x86_64 & ARM64' if has_arm64 else 'x86_64'
    arch_switch = (
        '<div class="dl-arch-switch" role="group" aria-label="CPU architecture">'
        '<button type="button" class="dl-arch-btn" data-arch-pick="x86_64" aria-pressed="true">x86_64</button>'
        '<button type="button" class="dl-arch-btn" data-arch-pick="arm64" aria-pressed="false">ARM64</button>'
        '</div>'
    ) if has_arm64 else ''
    body = (
        f'<div class="dl-linux-bar">{toc}{arch_switch}</div>'
        + f'<p class="dl-linux-help">{escape(LINUX_HELP)}</p>'
        + '<div class="dl-distro-grid">'
        + ''.join(_linux_block(slug, heading, block_body, badge) for slug, _, heading, badge, block_body in blocks)
        + '</div>'
    )
    return _linux_panel(body, subtitle, arches)


def content(release):
    minimum = (release or DEFAULTS)['min_macos']
    promises = ''.join(f'<li>{CHECK_ICON}<span>{escape(item)}</span></li>' for item in PROMISES)
    hero_copy = (
        '<div class="dl-hero-copy">'
        f'<h1 class="rise">{TITLE}</h1>'
        f'<p class="dl-lede rise">{escape(LEDE)}</p>'
        f'<ul class="dl-promises rise">{promises}</ul>'
        '<p class="dl-hero-more rise"><a href="/screenshots/">See macOS, Linux &amp; iPadOS screenshots &rarr;</a></p>'
        '</div>'
    )
    upcoming = (
        # With a published release macOS, Linux, and iPadOS have main buttons, so only Windows waits here.
        '<div class="dl-upcoming" aria-label="Other platforms">'
        + ('' if release else '<a class="dl-os-btn dl-linux-link" href="#linux"><span>Linux</span><span class="dl-soon">1.0</span></a>')
        + '<button type="button" class="dl-os-btn" disabled><span>Windows</span><span class="dl-soon">Soon</span></button>'
        + ('' if release else '<a class="dl-os-btn dl-ipad-link" href="/ipad/"><span>iPadOS</span><span class="dl-soon">Public TestFlight</span></a>')
        + '</div>'
    )
    if release:
        shown = facts(release)
        name = release['dmg_url'].rsplit('/', 1)[1]
        cmd = f'shasum -a 256 ~/Downloads/{name}'
        brew_cmd = 'brew install --cask bitbonsai/tap/myarc'
        pill = '' if is_semver(shown['Version']) else '<span class="dl-pill">1.0</span>'
        card = (
            '<div class="download-box rise">'
            '<div class="dl-card-head">'
            f'<div class="dl-ver-wrap"><span class="dl-version">v{escape(shown["Version"])}</span>{pill}</div>'
            f'<span class="dl-date">{escape(shown["Date"])}</span>'
            '</div>'
            f'<div class="dl-ctas">{os_ctas(release["dmg_url"], "#linux", DOWNLOAD_ICON)}<a class="button os-cta" data-os="ipados" href="/ipad/">{DOWNLOAD_ICON}Download for iPadOS <span class="dl-btn-badge">Public TestFlight</span></a></div>'
            f'<p class="dl-submeta">{escape(shown["Size"])} · Apple silicon · macOS {escape(minimum)}+ · Notarized</p>'
            '<div class="dl-brew">'
            '<p class="dl-brew-label">Or install with Homebrew</p>'
            f'<div class="dl-cmd"><pre><code>{escape(brew_cmd)}</code></pre>'
            f'<button type="button" class="dl-copy" data-copy="{escape(brew_cmd, quote=True)}">Copy</button></div>'
            '</div>'
            f'{upcoming}'
            '<details class="dl-verify">'
            f'<summary><span>Verify download (SHA-256)</span>{CHEVRON_ICON}</summary>'
            '<div class="dl-verify-body">'
            f'<p class="dl-hash-label">SHA-256</p><code class="dl-hash">{escape(shown["SHA-256"])}</code>'
            f'<div class="dl-cmd"><pre><code>{escape(cmd)}</code></pre>'
            f'<button type="button" class="dl-copy" data-copy="{escape(cmd, quote=True)}">Copy</button></div>'
            '</div></details>'
            '</div>'
        )
    else:
        card = (
            '<div class="download-box dl-coming rise">'
            '<h2>First 1.0 release coming soon</h2>'
            f'<p>There is no download yet. The <a href="{escape(DEFAULTS["release_url"], quote=True)}">releases page</a> will list each build when it exists.</p>'
            f'{upcoming}'
            '</div>'
        )

    sections = f'<section class="dl-hero">{hero_copy}{card}</section>'

    if release:
        steps = [
            ('1', 'Download the DMG', f'Apple silicon Mac on macOS {minimum} or later. Intel Macs will not run it.'),
            ('2', 'Drag to Applications', 'Open the disk image and drop myArc into Applications.'),
            ('3', 'Open and allow once', 'Apple has notarized each build, so macOS asks once. Click Open, then Always Allow if it asks for your login keychain.'),
        ]
        step_items = ''.join(
            f'<li><h3><span class="dl-step-num" aria-hidden="true">{num}.</span> {escape(title)}</h3><p>{escape(desc)}</p></li>'
            for num, title, desc in steps
        )
        sections += (
            '<section class="dl-section">'
            '<div class="dl-section-head"><h2>First launch on macOS</h2>'
            '<a class="dl-more" href="/docs/install/">Install and update guide &rarr;</a></div>'
            f'<ol class="dl-steps">{step_items}</ol>'
            '</section>'
        )

    sections += linux_section((release or {}).get('linux'))

    shown_releases = (release or DEFAULTS)['release_url']
    sections += (
        '<section class="dl-section dl-footer-bar">'
        '<ul class="dl-links">'
        '<li><a href="https://app.slirc.org/#myarc-general">Feedback and chat</a><p>Read #general on Slirc without an account, or join <a href="https://www.reddit.com/r/myArcBrowser/">r/myArcBrowser</a> on Reddit.</p></li>'
        f'<li><a href="{REPO}/issues">Report a problem</a><p>Include your myArc and OS versions, and leave out private pages.</p></li>'
        f'<li><a href="{escape(shown_releases, quote=True)}">GitHub releases</a><p>Every published build.</p></li>'
        f'<li><a href="{REPO}/blob/main/browser/README.md">Build from source</a><p>Clone <a href="{REPO}">bitbonsai/myarc</a> and compile it yourself.</p></li>'
        '</ul>'
        '<p class="dl-legal">'
        f'GPL-3.0 (<a href="{REPO}/blob/main/LICENSE">LICENSE</a>). '
        f'Bundled components keep their own licenses (<a href="{REPO}/blob/main/ATTRIBUTION.md">ATTRIBUTION.md</a>, '
        f'<a href="{REPO}/blob/main/browser/evidence/dependency-licenses.json">dependency inventory</a>). '
        'Independent project, separate from Arc and The Browser Company.'
        '</p>'
        '</section>'
    )
    return sections


COPY_SCRIPT = """<script>
  (() => {
    const linuxDetails = document.querySelector('#linux .dl-linux-details')
    const openLinux = () => { if (linuxDetails) linuxDetails.open = true }
    const smooth = () => matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth'
    if (location.hash === '#linux' || location.hash.startsWith('#linux-')) openLinux()
    window.addEventListener('hashchange', () => {
      if (location.hash === '#linux' || location.hash.startsWith('#linux-')) openLinux()
    })
    document.querySelectorAll('a[href="#linux"]').forEach((link) => {
      link.addEventListener('click', (event) => {
        openLinux()
        const target = document.getElementById('linux')
        if (target) {
          event.preventDefault()
          history.replaceState(null, '', '#linux')
          target.scrollIntoView({ behavior: smooth(), block: 'start' })
        }
      })
    })
    document.querySelectorAll('.dl-linux-toc a[href^="#linux-"]').forEach((link) => {
      link.addEventListener('click', (event) => {
        const target = document.getElementById(link.getAttribute('href').slice(1))
        if (!target) return
        event.preventDefault()
        openLinux()
        history.replaceState(null, '', link.getAttribute('href'))
        target.scrollIntoView({ behavior: smooth(), block: 'start' })
      })
    })
    const archButtons = [...document.querySelectorAll('.dl-arch-btn')]
    const archVariants = [...document.querySelectorAll('.dl-variant[data-arch]')]
    if (archButtons.length && archVariants.length) {
      const setArch = (arch) => {
        archButtons.forEach((btn) => btn.setAttribute('aria-pressed', String(btn.dataset.archPick === arch)))
        archVariants.forEach((el) => { el.hidden = el.dataset.arch !== arch })
      }
      archButtons.forEach((btn) => btn.addEventListener('click', () => setArch(btn.dataset.archPick)))
      const ua = (navigator.platform || '') + ' ' + (navigator.userAgent || '')
      const guess = /aarch64|arm64/i.test(ua) ? 'arm64' : 'x86_64'
      setArch(guess)
      if (navigator.userAgentData?.getHighEntropyValues) {
        navigator.userAgentData.getHighEntropyValues(['architecture']).then((data) => {
          if (data && /arm/i.test(data.architecture || '')) setArch('arm64')
        }).catch(() => {})
      }
    }
    document.querySelectorAll('.dl-copy').forEach((button) => {
      if (!navigator.clipboard) { button.hidden = true; return }
      let timer = 0
      button.addEventListener('click', async () => {
        try {
          await navigator.clipboard.writeText(button.dataset.copy)
          button.textContent = 'Copied'
          clearTimeout(timer)
          timer = setTimeout(() => { button.textContent = 'Copy' }, 1800)
        } catch {}
      })
    })
  })()
</script>"""


CSS = '''
    .journal.download-page { max-width: 64rem; padding: 3rem 0 5rem }
    .download-page { --dl-surface: color-mix(in srgb, var(--page) 92%, rgb(var(--link-rgb))); --dl-border: color-mix(in srgb, currentColor 12%, transparent) }

    /* Hero: editorial title left, tactile release card right over a subtle ribbon wash. */
    .dl-hero { position: relative; display: grid; grid-template-columns: minmax(0, 1.15fr) minmax(0, 1fr); align-items: start; gap: 2.5rem 3.5rem }
    .dl-hero::before { content: ''; position: absolute; z-index: -1; top: -4rem; right: -4rem; width: 36rem; height: 28rem; pointer-events: none; filter: blur(3.5rem); opacity: .45;
      background: radial-gradient(42% 45% at 35% 40%, rgb(26 133 255 / .42), transparent 70%), radial-gradient(36% 42% at 68% 35%, rgb(124 108 255 / .36), transparent 70%), radial-gradient(40% 42% at 55% 72%, rgb(255 122 92 / .3), transparent 70%) }
    .download-page h1 { font-size: 4rem; line-height: 1.02; letter-spacing: -.045em; max-width: 14ch }
    .dl-lede { margin-top: 1.25rem; max-width: 42ch; color: var(--quiet); font-size: 1.25rem; line-height: 1.48 }
    .dl-promises { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: .625rem 1.25rem; margin-top: 1.5rem; padding: 0; list-style: none }
    .dl-promises li { display: flex; align-items: baseline; gap: .5rem; font-size: 1rem; font-weight: 500; color: var(--text) }
    .dl-check { width: .9375rem; height: .9375rem; flex: none; color: var(--link-solid); transform: translateY(.125rem) }
    .dl-hero-more { margin-top: 1.5rem; font-size: 1rem; font-weight: 500 }

    /* Release card */
    .download-box { padding: 1.75rem; border-radius: 1.5rem; border: 1px solid var(--dl-border);
      background: color-mix(in srgb, var(--page) 82%, transparent);
      -webkit-backdrop-filter: blur(1.25rem); backdrop-filter: blur(1.25rem);
      box-shadow: inset 0 1px 0 rgb(255 255 255 / .55), 0 1.25rem 2.75rem -1.5rem rgb(16 28 43 / .22) }
    .dl-coming h2 { font-size: 1.5rem }
    .dl-coming p { margin-top: .75rem; color: var(--quiet) }
    .dl-card-head { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .25rem 1rem }
    .dl-ver-wrap { display: inline-flex; align-items: center; gap: .5rem }
    .dl-version { font-size: 1.375rem; font-weight: 600; letter-spacing: -.02em; font-variant-numeric: tabular-nums }
    .dl-pill { display: inline-flex; align-items: center; padding: .15rem .55rem; border-radius: 999px; font-size: .75rem; font-weight: 600; letter-spacing: .02em; color: var(--link-solid); background: rgb(var(--link-rgb) / .1); border: 1px solid rgb(var(--link-rgb) / .24) }
    .dl-date { color: var(--quiet); font-size: .9375rem; white-space: nowrap }
    .dl-ctas { display: grid; gap: .625rem; margin-top: 1.25rem }
    .dl-ctas .button { display: grid; grid-template-columns: 1.25rem 1fr 1.25rem; align-items: center; justify-items: center; width: 100%; padding: 1rem 1.375rem; font-size: 1.125rem }
    .dl-btn-badge { position: absolute; right: 1.125rem; display: inline-flex; align-items: center; padding: .1rem .5rem; border-radius: 999px; font-size: .75rem; font-weight: 600; letter-spacing: .02em; color: var(--link-solid); background: rgb(var(--link-rgb) / .12); border: 1px solid rgb(var(--link-rgb) / .28) }
    .dl-icon { width: 1.25rem; height: 1.25rem; flex: none }
    .dl-submeta { margin-top: .75rem; text-align: center; color: var(--quiet); font-size: .9375rem }
    .dl-upcoming { display: grid; grid-template-columns: repeat(auto-fit, minmax(0, 1fr)); gap: .625rem; margin-top: 1rem }
    .dl-os-btn { display: flex; align-items: center; justify-content: space-between; gap: .5rem; width: 100%; padding: .5625rem .875rem; border-radius: .75rem; border: 1px dashed color-mix(in srgb, currentColor 20%, transparent); background: transparent; color: var(--quiet); font: inherit; font-size: .875rem; font-weight: 500; cursor: not-allowed }
    .dl-linux-link, .dl-ipad-link { cursor: pointer; border-style: solid; color: var(--link-solid); text-decoration: none }
    .dl-linux-link:hover, .dl-linux-link:focus-visible, .dl-ipad-link:hover, .dl-ipad-link:focus-visible { border-color: var(--link-solid) }

    /* Linux Beta expandable panel */
    #linux { scroll-margin-top: 2rem }
    .dl-linux-panel { transition: border-color .2s ease }
    .dl-linux-panel:hover { border-color: color-mix(in srgb, var(--link-solid) 35%, transparent) }
    .dl-linux-details, .dl-verify, .dl-asset-verify { interpolate-size: allow-keywords }
    .dl-linux-details::details-content, .dl-verify::details-content, .dl-asset-verify::details-content { block-size: 0; opacity: 0; overflow: clip; transition: block-size .32s var(--ease), opacity .24s ease, content-visibility .32s allow-discrete }
    .dl-linux-details[open]::details-content, .dl-verify[open]::details-content, .dl-asset-verify[open]::details-content { block-size: auto; opacity: 1 }
    .dl-linux-details > summary { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .75rem 1.5rem; list-style: none; cursor: pointer }
    .dl-linux-details > summary::-webkit-details-marker { display: none }
    .dl-linux-title-wrap { display: flex; flex-wrap: wrap; align-items: center; gap: .375rem .75rem }
    .dl-linux-sub { flex-basis: 100%; color: var(--quiet); font-size: .9375rem }
    .dl-linux-toggle { display: inline-flex; align-items: center; gap: .5rem; padding: .4375rem .875rem; border-radius: 999px; border: 1px solid var(--dl-border); background: color-mix(in srgb, currentColor 4%, transparent); color: var(--text); font-size: .875rem; font-weight: 600; transition: border-color .15s ease, color .15s ease, background-color .15s ease }
    .dl-linux-details > summary:hover .dl-linux-toggle, .dl-linux-details > summary:focus-visible .dl-linux-toggle { border-color: var(--link-solid); color: var(--link-solid); background: rgb(var(--link-rgb) / .08) }
    .dl-toggle-open { display: none }
    .dl-linux-details[open] .dl-toggle-closed { display: none }
    .dl-linux-details[open] .dl-toggle-open { display: inline }
    .dl-linux-details[open] > summary .dl-chevron { transform: rotate(180deg) }
    .dl-linux-body { margin-top: 1.5rem; padding-top: 1.5rem; border-top: 1px solid var(--dl-border) }
    .dl-linux-help { color: var(--quiet); font-size: .9375rem; line-height: 1.55; max-width: 70ch }
    .dl-linux-body > .button { margin-top: 1rem }
    .dl-linux-note { margin-top: .875rem; color: var(--quiet); font-size: .9375rem; line-height: 1.5 }
    .dl-linux-bar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .75rem 1rem; margin-bottom: 1.25rem }
    .dl-linux-toc { display: flex; flex-wrap: wrap; align-items: center; gap: .5rem }
    .dl-toc-label { color: var(--quiet); font-size: .8125rem; font-weight: 600; letter-spacing: .04em; text-transform: uppercase; margin-right: .25rem }
    .dl-linux-toc a { display: inline-flex; align-items: center; padding: .35rem .85rem; border-radius: 999px; border: 1px solid var(--dl-border); background: color-mix(in srgb, currentColor 4%, transparent); color: var(--text); font-size: .875rem; font-weight: 500; text-decoration: none; transition: border-color .15s ease, color .15s ease, background-color .15s ease }
    .dl-linux-toc a:hover, .dl-linux-toc a:focus-visible { border-color: var(--link-solid); color: var(--link-solid); background: rgb(var(--link-rgb) / .08) }
    .dl-arch-switch { display: inline-flex; padding: .2rem; border-radius: 999px; border: 1px solid var(--dl-border); background: color-mix(in srgb, currentColor 4%, transparent); gap: .2rem }
    .dl-arch-btn { padding: .3rem .8rem; border: 0; border-radius: 999px; background: transparent; color: var(--quiet); font: inherit; font-size: .8125rem; font-weight: 600; cursor: pointer; transition: background-color .15s ease, color .15s ease }
    .dl-arch-btn:hover, .dl-arch-btn:focus-visible { color: var(--text) }
    .dl-arch-btn[aria-pressed="true"] { background: var(--blue); color: #fff }
    .dl-variant[hidden] { display: none }
    .dl-soon { font-size: .8125rem; font-weight: 500; opacity: .72 }

    /* Distro cards inside Linux Beta */
    .dl-distro-grid { display: grid; grid-template-columns: minmax(0, 1fr); gap: 1.25rem; margin-top: 1.5rem }
    .dl-asset { min-width: 0; padding: 1.375rem 1.5rem; border-radius: 1.125rem; border: 1px solid var(--dl-border); background: color-mix(in srgb, var(--page) 88%, transparent); scroll-margin-top: 2rem }
    .dl-asset-head { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: .5rem 1rem; margin-bottom: .75rem }
    .dl-asset h3 { font-size: 1.25rem; letter-spacing: -.02em }
    .dl-distro-badge { padding: .15rem .55rem; border-radius: .5rem; font-size: .8125rem; font-weight: 600; color: var(--quiet); background: color-mix(in srgb, currentColor 6%, transparent) }
    .dl-variant { min-width: 0; padding-top: .875rem }
    .dl-variant + .dl-variant { margin-top: 1rem; padding-top: 1rem; border-top: 1px dashed var(--dl-border) }
    .dl-variant-head { display: flex; flex-wrap: wrap; align-items: center; gap: .375rem .625rem }
    .dl-arch-tag { display: inline-flex; align-items: center; padding: .125rem .5rem; border-radius: .375rem; font-size: .75rem; font-weight: 700; letter-spacing: .03em; color: var(--text); background: color-mix(in srgb, currentColor 8%, transparent) }
    .dl-variant-link { font-weight: 600; font-size: 1rem; overflow-wrap: anywhere }
    .dl-variant-note { margin-top: .375rem; color: var(--quiet); font-size: .9375rem }
    .dl-asset .dl-cmd { margin-top: .625rem }
    .dl-asset-verify { margin-top: .5rem }
    .dl-asset-verify summary { display: inline-flex; align-items: center; gap: .375rem; list-style: none; cursor: pointer; color: var(--quiet); font-size: .8125rem; font-weight: 500; transition: color .15s ease }
    .dl-asset-verify summary::-webkit-details-marker { display: none }
    .dl-asset-verify summary:hover, .dl-asset-verify summary:focus-visible { color: var(--text) }
    .dl-asset-verify[open] .dl-chevron { transform: rotate(180deg) }
    .dl-asset-hash { margin-top: .375rem; font-size: .8125rem; color: var(--quiet); word-break: break-all }
    .dl-asset-hash code { font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace; color: var(--text) }
    .dl-callout { margin-top: 1rem; padding: .75rem 1rem; border-radius: .75rem; border-left: 3px solid rgb(var(--link-rgb) / .55); background: rgb(var(--link-rgb) / .06); color: var(--quiet); font-size: .875rem; line-height: 1.5 }
    .dl-callout code { color: var(--text); font-weight: 500 }

    /* Homebrew install option */
    .dl-brew { margin-top: 1.125rem; padding-top: 1rem; border-top: 1px solid var(--dl-border) }
    .dl-brew-label { color: var(--quiet); font-size: .875rem; font-weight: 500 }
    .dl-brew .dl-cmd { margin-top: .5rem }

    /* Progressive SHA-256 verification disclosure */
    .dl-verify { margin-top: 1.25rem; padding-top: 1rem; border-top: 1px solid var(--dl-border) }
    .dl-verify summary { display: flex; align-items: center; justify-content: space-between; gap: .75rem; list-style: none; cursor: pointer; color: var(--quiet); font-size: .9375rem; font-weight: 500; transition: color .15s ease }
    .dl-verify summary::-webkit-details-marker { display: none }
    .dl-verify summary:hover, .dl-verify summary:focus-visible { color: var(--text) }
    .dl-chevron { width: 1rem; height: 1rem; flex: none; transition: transform .2s var(--ease) }
    .dl-verify[open] .dl-chevron { transform: rotate(180deg) }
    .dl-verify-body { margin-top: .875rem }
    .dl-hash-label { color: var(--quiet); font-size: .875rem; font-weight: 600; letter-spacing: .04em; text-transform: uppercase }
    .dl-hash { display: block; margin-top: .25rem; font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace; font-size: .875rem; line-height: 1.45; word-break: break-all; color: var(--text) }
    .dl-cmd { display: flex; align-items: center; gap: .625rem; min-width: 0; max-width: 100%; margin-top: .75rem; padding: .4375rem .5rem .4375rem .875rem; border-radius: .75rem; background: var(--panel); color: var(--ivory) }
    .dl-cmd pre { flex: 1; min-width: 0; margin: 0; padding: .25rem 0; overflow-x: auto; scrollbar-width: none; background: none; color: inherit; font-family: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace; font-size: .875rem; line-height: 1.45; -webkit-text-size-adjust: 100%; text-size-adjust: 100% }
    .dl-cmd pre::-webkit-scrollbar { display: none }
    .dl-cmd code { font-family: inherit; white-space: nowrap }
    .dl-copy { flex: none; padding: .375rem .75rem; border: 1px solid rgb(255 255 255 / .22); border-radius: .5rem; background: rgb(255 255 255 / .1); color: var(--ivory); font: inherit; font-size: .875rem; font-weight: 500; cursor: pointer; transition: background-color .15s ease }
    .dl-copy:hover, .dl-copy:focus-visible { background: rgb(255 255 255 / .2) }

    /* Sections below hero */
    .dl-section { margin-top: 4rem }
    .dl-section-head, .dl-panel-head { display: flex; flex-wrap: wrap; align-items: baseline; justify-content: space-between; gap: .5rem 1rem }
    .download-page h2 { font-size: 1.75rem; letter-spacing: -.03em; line-height: 1.2 }
    .dl-more { font-size: 1rem; font-weight: 500; white-space: nowrap }

    /* 3-step horizontal install strip (unboxed editorial columns, matching the homepage rhythm). */
    .dl-steps { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 1.75rem 2.5rem; margin: 1.75rem 0 0; padding: 1.75rem 0 0; list-style: none; border-top: 1px solid var(--dl-border) }
    .dl-step-num { color: var(--quiet); font-weight: 500; font-variant-numeric: tabular-nums }
    .dl-steps h3 { font-size: 1.25rem; letter-spacing: -.02em }
    .dl-steps p { margin-top: .5rem; color: var(--quiet); font-size: 1rem; line-height: 1.5 }

    /* Two-column Ready to try / Keep in mind */
    .dl-split { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 1.5rem }
    .dl-panel { padding: 1.75rem; border-radius: 1.5rem; border: 1px solid var(--dl-border); background: color-mix(in srgb, var(--page) 78%, transparent) }
    .dl-panel-quiet { background: color-mix(in srgb, var(--page) 92%, rgb(var(--link-rgb) / .2)) }
    .dl-list { margin: 1.25rem 0 0; padding: 0; list-style: none }
    .dl-list li { font-size: 1rem; line-height: 1.5; color: var(--quiet) }
    .dl-list li + li { margin-top: .875rem; padding-top: .875rem; border-top: 1px solid color-mix(in srgb, currentColor 10%, transparent) }
    .dl-list strong { color: var(--text); font-weight: 600 }
    .download-page kbd { padding: .05em .35em; border: 1px solid color-mix(in srgb, currentColor 18%, transparent); border-bottom-width: 2px; border-radius: .375rem; background: color-mix(in srgb, currentColor 6%, transparent); font-family: inherit; font-size: .9375rem; font-weight: 500; color: var(--text); white-space: nowrap }

    /* Bottom links + compact legal */
    .dl-footer-bar { padding-top: 2.5rem; border-top: 1px solid var(--dl-border) }
    .dl-links { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 1.25rem 2rem; padding: 0; list-style: none }
    .dl-links > li > a { font-weight: 600; font-size: 1.0625rem }
    .dl-links p { margin-top: .25rem; color: var(--quiet); font-size: 1rem; line-height: 1.45 }
    .dl-legal { margin-top: 2rem; color: var(--quiet); font-size: .9375rem; line-height: 1.55; max-width: 72ch }

    @media (prefers-color-scheme: dark) {
      .download-page { --dl-border: rgb(255 255 255 / .12) }
      .download-box { background: color-mix(in srgb, var(--panel) 84%, transparent);
        box-shadow: inset 0 1px 0 rgb(255 255 255 / .12), 0 1.5rem 3rem -1.5rem rgb(0 0 0 / .75) }
      .dl-os-btn { background: rgb(255 255 255 / .03) }
      .dl-panel { background: color-mix(in srgb, var(--panel) 55%, transparent) }
      .dl-panel-quiet { background: color-mix(in srgb, var(--panel) 72%, rgb(var(--link-rgb) / .14)) }
      .dl-asset { background: color-mix(in srgb, var(--panel) 74%, transparent) }
      .dl-cmd { background: #09111b; border: 1px solid rgb(255 255 255 / .08) }
    }

    @media (max-width: 56rem) {
      .dl-hero { grid-template-columns: minmax(0, 1fr); gap: 2rem }
      .dl-hero::before { right: -2rem; width: 26rem; height: 22rem }
      .dl-steps, .dl-split { grid-template-columns: minmax(0, 1fr) }
      .dl-links { grid-template-columns: repeat(2, minmax(0, 1fr)) }
    }

    @media (max-width: 48rem) {
      .journal.download-page { padding: 2rem 0 4rem }
      .download-page h1 { font-size: 2.75rem }
      .dl-lede { font-size: 1.125rem }
      .dl-promises, .dl-links { grid-template-columns: minmax(0, 1fr) }
      .download-box, .dl-panel { padding: 1.375rem }
      .dl-section { margin-top: 3rem }
    }

    @media (prefers-reduced-motion: reduce) {
      .dl-chevron, .dl-verify summary, .dl-copy, .dl-linux-details::details-content, .dl-linux-toggle { transition: none }
    }
'''


def apply_release(template, release, changelog=''):
    """Add the header link, homepage call to action and Recent updates only for a published release."""
    template = template.replace('<!--changelog-->', changelog if release else '')
    link = '<a class="button download-link" href="/download/">Download</a>' if release else ''
    template = template.replace('<!--download-nav-->', link)
    big = '<a class="button" href="/download/">Download</a>' if release else ''
    template = template.replace('<!--works-download-->', big)
    if release:
        if is_semver(release['version']):
            latest = f'<a href="/download/">Download myArc v{escape(release["version"])} &rarr;</a> '
        else:
            latest = f'<a href="/download/">Download myArc 1.0 ({release["version"]}) &rarr;</a> '
    else:
        latest = ''
    template = template.replace('<!--latest-release-->', latest)
    if release:
        template = re.sub(r'<!--cta-->.*?<!--/cta-->', lambda _: os_ctas('/download/', '/download/#linux') + OS_SCRIPT, template, count=1, flags=re.S)
        if is_semver(release['version']):
            day = date.fromisoformat(release['date'])
            version = f'<span class="v1-tag">v{escape(release["version"])}</span> <span class="cta-dot" aria-hidden="true">·</span> <a class="changelog-link" href="{REPO}/releases">{day:%b} {day.day}, {day.year}</a>'
        else:
            version = f'<span class="v1-tag">1.0</span> <span class="cta-dot" aria-hidden="true">·</span> <a class="changelog-link" href="{REPO}/releases">v{escape(release["version"])}</a>'
        template = re.sub(r'<!--works-label-->.*?<!--/works-label-->', lambda _: version, template, count=1, flags=re.S)
    return re.sub(r'<!--/?(?:cta|works-label)-->', '', template)


def build_download(root, template, embed, release):
    page = page_shell(template, TITLE, SUMMARY, URL, content(release))
    schema = {'@context': 'https://schema.org', '@graph': [
        {'@type': 'WebPage', 'name': TITLE, 'description': SUMMARY, 'url': URL, 'inLanguage': 'en', 'isPartOf': {'@type': 'WebSite', 'name': 'myArc', 'url': 'https://myarc.dev/'}},
        {'@type': 'BreadcrumbList', 'itemListElement': [{'@type': 'ListItem', 'position': 1, 'name': 'myArc', 'item': 'https://myarc.dev/'}, {'@type': 'ListItem', 'position': 2, 'name': 'Download', 'item': URL}]}]}
    page = re.sub(r'(<script type="application/ld\+json">).*?(</script>)', lambda match: match[1] + json.dumps(schema).replace('<', '\\u003c') + match[2], page, count=1, flags=re.S)
    page = page.replace(' aria-current="page"', '').replace('<main id="main" class="journal">', '<main id="main" class="journal download-page">', 1)
    page = page.replace('</style>', CSS + '  </style>', 1)
    if release:
        page = page.replace('class="button download-link"', 'class="button download-link" aria-current="page"')
    page = page.replace('</body>', OS_SCRIPT + COPY_SCRIPT + '</body>', 1)
    folder = Path(root) / 'download'
    folder.mkdir(exist_ok=True)
    # Shared hashed assets live with the blog, which the build always creates first.
    (folder / 'index.html').write_text(embed(page, '../blog/'))
