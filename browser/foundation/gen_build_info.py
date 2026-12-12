#!/usr/bin/env python3
"""Writes a tiny header defining MYARC_GIT_COMMIT for the myarc repo."""

import os
import subprocess
import sys


def main() -> int:
  out_path = sys.argv[1]
  repo_dir = os.path.dirname(os.path.realpath(__file__))
  try:
    sha = subprocess.check_output(
        ['git', '-C', repo_dir, 'rev-parse', '--short', 'HEAD'],
        stderr=subprocess.DEVNULL,
        text=True,
    ).strip()
  except Exception:
    sha = ''
  content = (
      '#ifndef MYARC_BUILD_INFO_H_\n'
      '#define MYARC_BUILD_INFO_H_\n'
      f'#define MYARC_GIT_COMMIT "{sha}"\n'
      '#endif  // MYARC_BUILD_INFO_H_\n'
  )
  os.makedirs(os.path.dirname(out_path), exist_ok=True)
  if os.path.exists(out_path):
    with open(out_path, 'r', encoding='utf-8') as f:
      if f.read() == content:
        return 0
  with open(out_path, 'w', encoding='utf-8') as f:
    f.write(content)
  return 0


if __name__ == '__main__':
  raise SystemExit(main())
