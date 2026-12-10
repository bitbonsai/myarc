#!/usr/bin/env python3
"""Compile and check the native welcome column at normal and compact heights."""

from pathlib import Path
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
compiler = shutil.which('clang++') or shutil.which('g++')
if not compiler:
    raise SystemExit('C++ compiler required')

with tempfile.TemporaryDirectory(prefix='myarc-welcome-layout-') as temp:
    source = Path(temp) / 'check.cc'
    binary = Path(temp) / 'check'
    source.write_text(r'''
#include <cassert>
#include "browser/foundation/welcome_layout.h"
int main() {
  for (int headline : {30, 36, 48, 64}) {
    for (bool import : {false, true}) {
      for (int height = 0; height <= 1800; ++height) {
        const auto c = myarc::welcome::LayoutColumn(height, headline, import);
        assert(c.top >= 0 && c.mark >= 0 && c.mark_gap >= 0);
        assert(c.headline >= 0 && c.choice_gap >= 0);
        assert(c.button >= 0 && c.button_gap >= 0);
        int bottom = c.top + c.mark + c.mark_gap + c.headline + c.choice_gap;
        bottom += c.button + (import ? c.button_gap + c.button : 0);
        assert(bottom <= height);
        if (height >= headline + (import ? 84 : 42)) {
          assert(c.headline == headline && c.button == 42);
        }
        if (height >= 600) {
          assert(c.mark == 120 && c.mark_gap == 28 && c.choice_gap == 36);
        }
      }
    }
  }
  const auto small = myarc::welcome::LayoutColumn(280, 36, true);
  assert(small.mark < 120 && small.button == 42 && small.headline == 36);
}
''', encoding='utf-8')
    subprocess.run([compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror',
                    '-I', str(root), str(source), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('Welcome layout: 14,408 height/font/import cases passed')
