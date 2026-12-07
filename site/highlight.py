"""Build-time syntax highlighting for fenced code blocks, with no runtime script.

markdown-it calls highlight_code for every fence. Known languages come back as
escaped HTML with <span class="tk-..."> around tokens; unknown ones return ''
so markdown-it escapes the block itself and it renders plain.
"""
from html import escape
import re

# c: comment, s: string, k: command, key or section, v: variable, flag or value.
SH = re.compile(r'''(?mx)
    (?P<c>(?:^|(?<=\s))\#.*$)
  | (?P<s>"(?:\\.|[^"\\\n])*"|'[^'\n]*')
  | (?P<v>\$\{[^}\n]*\}|\$[A-Za-z_][A-Za-z0-9_]*|(?<![\w-])--?[A-Za-z][\w-]*)
  | (?:^|(?<=&&\ )|(?<=\|\ )|(?<=;\ )|(?<=sudo\ ))(?P<k>[A-Za-z_][\w.-]*)(?=\s|$)
''')
JSON = re.compile(r'''(?x)
    (?P<k>"(?:\\.|[^"\\\n])*"(?=\s*:))
  | (?P<s>"(?:\\.|[^"\\\n])*")
  | (?P<v>-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?|\b(?:true|false|null)\b)
''')
INI = re.compile(r'''(?mx)
    (?P<c>^[ \t]*[\#;].*$)
  | (?P<k>^\[[^\]\n]*\]$|^[ \t]*[\w.-]+(?=[ \t]*=))
  | (?P<s>"(?:\\.|[^"\\\n])*"|'[^'\n]*')
''')
# Sway and i3 config: a command, then [criteria="..."] and arguments.
SWAY = re.compile(r'''(?mx)
    (?P<c>^[ \t]*\#.*$)
  | (?P<s>"(?:\\.|[^"\\\n])*"|'[^'\n]*')
  | (?P<v>[A-Za-z_][\w-]*(?==))
  | ^[ \t]*(?P<k>[A-Za-z_][\w-]*)
''')
LUA = re.compile(r'''(?x)
    (?P<c>--[^\n]*)
  | (?P<s>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
  | (?P<k>\b(?:and|break|do|else|elseif|end|for|function|if|in|local|not|or|repeat|return|then|until|while)\b
        |[A-Za-z_][\w.:]*(?=\())
  | (?P<v>\b(?:true|false|nil)\b|\b\d+(?:\.\d+)?\b|[A-Za-z_]\w*(?=\s*=(?!=)))
''')
# KDL, which niri uses: node names, then properties and values.
KDL = re.compile(r'''(?mx)
    (?P<c>//[^\n]*)
  | (?P<s>"(?:\\.|[^"\\\n])*")
  | (?P<v>[A-Za-z_][\w-]*(?==)|\b(?:true|false|null)\b|\#(?:true|false|null)\b|-?\b\d+(?:\.\d+)?\b)
  | ^[ \t]*(?P<k>[A-Za-z_][\w-]*)
''')
LANGUAGES = {'sway': SWAY, 'i3': SWAY, 'lua': LUA, 'kdl': KDL, 'sh': SH, 'bash': SH, 'shell': SH, 'zsh': SH, 'json': JSON, 'ini': INI, 'toml': INI}


def highlight_code(code, lang, _attrs=''):
    pattern = LANGUAGES.get((lang or '').lower())
    if pattern is None:
        return ''
    parts, last = [], 0
    for match in pattern.finditer(code):
        kind = match.lastgroup
        start, end = match.span(kind)
        if start < last or start == end:
            continue
        parts.append(escape(code[last:start], quote=False))
        parts.append(f'<span class="tk-{kind}">{escape(code[start:end], quote=False)}</span>')
        last = end
    parts.append(escape(code[last:], quote=False))
    return ''.join(parts)
