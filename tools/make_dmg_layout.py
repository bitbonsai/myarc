#!/usr/bin/env python3
"""Write the .DS_Store that lays out the mounted DMG volume, without Finder.

    python3 tools/make_dmg_layout.py <mounted volume>

The volume must already hold myArc.app, the Applications link and
.background/bg.tiff. The file is a Finder buddy-allocator store ("Bud1") with
one B-tree leaf, holding these records:

- `.` bwsp: window bounds (the background plus the title bar) with the
  toolbar, tab bar, sidebar, path and status bars off.
- `.` icvp: icon view, 128 px icons, labels below, no grid snapping, and the
  background picture as an alias record pointing at .background/bg.tiff.
- `.` vSrn: view version 1, which makes Finder read icvp.
- myArc.app and Applications Iloc: each icon's centre in window points.

Driving Finder with AppleScript would open the window over the user's desktop
and depends on Finder timing, so the store is built byte by byte instead,
following the format described by the ds_store and mac_alias Python packages.
Standard library only, so packaging needs nothing installed.
"""

import os
import plistlib
import struct
import sys
from pathlib import Path

WINDOW = (660, 420)
# Finder's WindowBounds is the whole window frame, so the title bar's height
# goes on top of the 420 pt background, or Finder crops it and scrolls.
# A Mac with View > Show Tab Bar on (NSWindowTabbingShoudShowTabBarKey) adds
# about 40 pt more and scrolls anyway; bwsp's ShowTabView can't override it.
TITLEBAR = 28
ORIGIN = (200, 120)
ICON_SIZE = 128
APP_SLOT = (170, 200)
APPS_SLOT = (490, 200)
BACKGROUND = '.background/bg.tiff'
# Seconds from the Mac epoch (1904) to the Unix epoch (1970).
MAC_EPOCH = 2082844800


def utf16(name):
    return name.encode('utf-16-be')


def record(name, code, kind, value):
    out = struct.pack('>I', len(name)) + utf16(name) + code + kind
    if kind == b'blob':
        return out + struct.pack('>I', len(value)) + value
    if kind == b'long':
        return out + struct.pack('>I', value)
    raise ValueError(kind)


def alias(volume, target):
    """A version 2 alias record for target on the mounted volume.

    Finder resolves it by volume name and path first, then by catalog IDs.
    HFS+ inode numbers are catalog node IDs, and stat's birth time on the
    mount point is the volume's creation date.
    """
    volume, target = Path(volume), Path(volume) / target
    volname = 'myArc'
    vol_date = int(os.stat(volume).st_birthtime) + MAC_EPOCH
    st = os.stat(target)
    crdate = int(st.st_birthtime) + MAC_EPOCH
    parent = target.parent
    rel = target.relative_to(volume)

    def pstr(s, size):
        b = s.encode('utf-8').replace(b':', b'/')
        return bytes([len(b)]) + b + b'\0' * (size - 1 - len(b))

    def tag(code, data):
        pad = b'\0' if len(data) & 1 else b''
        return struct.pack('>hh', code, len(data)) + data + pad

    body = struct.pack(
        '>h28sI2shI64sII4s4shhI2s10s',
        0,                          # kind: file
        pstr(volname, 28),
        vol_date,
        b'H+',                      # file system
        5,                          # disk type: ejectable
        os.stat(parent).st_ino,     # parent folder CNID
        pstr(target.name, 64),
        st.st_ino,                  # target CNID
        crdate,
        b'\0' * 4, b'\0' * 4,        # creator and type codes
        -1, -1,                     # levels from and to
        0,                          # volume attributes
        b'\0\0',
        b'\0' * 10,
    )
    name16 = utf16(target.name)
    vol16 = utf16(volname)
    tags = b''.join([
        tag(0, parent.name.encode()),                                  # folder name
        tag(16, struct.pack('>Q', vol_date * 65536)),                  # volume date
        tag(17, struct.pack('>Q', crdate * 65536)),                    # creation date
        tag(1, struct.pack('>I', os.stat(parent).st_ino)),             # CNID path
        tag(2, f'{volname}:{str(rel).replace("/", ":")}'.encode()),    # Carbon path
        tag(14, struct.pack('>H', len(name16) // 2) + name16),         # Unicode name
        tag(15, struct.pack('>H', len(vol16) // 2) + vol16),           # volume name
        tag(18, f'/{rel}'.encode()),                                   # POSIX path
        tag(19, f'/Volumes/{volname}'.encode()),                       # mount point
        struct.pack('>hh', -1, 0),
    ])
    data = body + tags
    return struct.pack('>4shh', b'\0' * 4, 8 + len(data), 2) + data


def records(volume):
    w, h = WINDOW
    bwsp = plistlib.dumps({
        'ContainerShowSidebar': False,
        'PreviewPaneVisibility': False,
        'ShowPathbar': False,
        'ShowSidebar': False,
        'ShowStatusBar': False,
        'ShowTabView': False,
        'ShowToolbar': False,
        'SidebarWidth': 0,
        'WindowBounds': f'{{{{{ORIGIN[0]}, {ORIGIN[1]}}}, {{{w}, {h + TITLEBAR}}}}}',
    }, fmt=plistlib.FMT_BINARY)
    icvp = plistlib.dumps({
        'arrangeBy': 'none',
        'backgroundColorBlue': 1.0,
        'backgroundColorGreen': 1.0,
        'backgroundColorRed': 1.0,
        'backgroundImageAlias': alias(volume, BACKGROUND),
        'backgroundType': 2,
        'gridOffsetX': 0.0,
        'gridOffsetY': 0.0,
        'gridSpacing': 100.0,
        'iconSize': float(ICON_SIZE),
        'labelOnBottom': True,
        'scrollPositionX': 0.0,
        'scrollPositionY': 0.0,
        'showIconPreview': False,
        'showItemInfo': False,
        'textSize': 13.0,
        'viewOptionsVersion': 1,
    }, fmt=plistlib.FMT_BINARY)

    def iloc(x, y):
        return struct.pack('>IIII', x, y, 0xFFFFFFFF, 0xFFFF0000)

    entries = [
        ('.', b'bwsp', b'blob', bwsp),
        ('.', b'icvp', b'blob', icvp),
        ('.', b'vSrn', b'long', 1),
        ('Applications', b'Iloc', b'blob', iloc(*APPS_SLOT)),
        ('myArc.app', b'Iloc', b'blob', iloc(*APP_SLOT)),
    ]
    # Finder keeps records sorted by case-folded name, then code.
    entries.sort(key=lambda e: (e[0].lower(), e[1]))
    return [record(*e) for e in entries]


def store(volume):
    """Lay out the buddy allocator by hand.

    Addresses are file offsets minus the 4-byte prefix, and each block sits
    at a multiple of its power-of-two size. The 32-byte header takes 0, the
    DSDB block 32, the allocator's root 2048 and the B-tree leaf 4096; the
    free lists hold every other buddy up to 2**31.
    """
    recs = records(volume)
    leaf = struct.pack('>II', 0, len(recs)) + b''.join(recs)
    if len(leaf) > 4096:
        raise SystemExit('.DS_Store records do not fit one 4 KiB node')

    offsets = [2048 | 11, 32 | 5, 4096 | 12]  # root, DSDB, leaf
    root = struct.pack('>II', len(offsets), 0)
    root += struct.pack(f'>{256}I', *(offsets + [0] * (256 - len(offsets))))
    root += struct.pack('>I', 1) + bytes([4]) + b'DSDB' + struct.pack('>I', 1)
    for width in range(32):
        free = [1 << width] if 6 <= width <= 10 or 13 <= width <= 30 else []
        root += struct.pack(f'>I{len(free)}I', len(free), *free)

    dsdb = struct.pack('>IIIII', 2, 0, len(recs), 1, 0x1000)
    buf = bytearray(4 + 8192)
    buf[0:36] = struct.pack('>I4sIII16s', 1, b'Bud1', 2048, len(root), 2048,
                            bytes.fromhex('0000100c000000870000200b00000000'))
    buf[4 + 32:4 + 32 + len(dsdb)] = dsdb
    buf[4 + 2048:4 + 2048 + len(root)] = root
    buf[4 + 4096:4 + 4096 + len(leaf)] = leaf
    return bytes(buf)


def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: make_dmg_layout.py <mounted volume>')
    volume = Path(sys.argv[1])
    for name in ('myArc.app', 'Applications', BACKGROUND):
        if not os.path.lexists(volume / name):
            raise SystemExit(f'missing on the volume: {name}')
    (volume / '.DS_Store').write_bytes(store(volume))
    print(volume / '.DS_Store')


if __name__ == '__main__':
    main()
