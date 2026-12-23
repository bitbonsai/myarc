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
    for (int choice : {44, 190, 290, 400}) {
      for (int height = 0; height <= 1800; ++height) {
        const auto c = myarc::welcome::LayoutColumn(height, headline, choice);
        assert(c.top >= 0 && c.mark >= 0 && c.mark_gap >= 0);
        assert(c.headline >= 0 && c.choice_gap >= 0 && c.choice >= 0);
        const int bottom = c.top + c.mark + c.mark_gap + c.headline +
                           c.choice_gap + c.choice;
        assert(bottom <= height);
        if (height >= headline + choice) {
          assert(c.headline == headline && c.choice == choice);
        }
        if (height >= headline + choice + 160) {
          assert(c.mark == 112 && c.mark_gap == 16 && c.choice_gap == 32);
        }
      }
    }
  }
  const auto small = myarc::welcome::LayoutColumn(420, 36, 290);
  assert(small.mark < 112 && small.choice == 290 && small.headline == 36);
}
''', encoding='utf-8')
    subprocess.run([compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror',
                    '-I', str(root), str(source), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('Welcome layout: 28,816 height/font/choice-height cases passed')
