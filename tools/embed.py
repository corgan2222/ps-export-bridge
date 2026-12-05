"""Turns web/index.html into src/web_index.h (a C string), so the payload carries the page.

Octal escapes (always three digits) for bytes outside printable ASCII and for quote, backslash and question mark
(no trigraphs), so no escape can swallow the next character."""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, 'rb').read()
lines = []
for i in range(0, len(data), 96):
    chunk = data[i:i + 96]
    lines.append('"' + ''.join('\\%03o' % b if (b < 32 or b > 126 or b in (34, 92, 63)) else chr(b) for b in chunk) + '"')
with open(dst, 'w', newline='\n') as f:
    f.write('/* Generated from web/index.html by tools/embed.py; do not edit. */\n#ifndef WEB_INDEX_H\n#define WEB_INDEX_H\n'
            'static const char WEB_INDEX[] =\n' + '\n'.join(lines) + ';\n#endif\n')
