"""Turns a file into a C header with one string, so the payload carries it: web/index.html as WEB_INDEX in
src/web_index.h, or any file under the name given third (python embed.py in out.h NAME).

Octal escapes (always three digits) for bytes outside printable ASCII and for quote, backslash and question mark
(no trigraphs), so no escape can swallow the next character."""
import sys

src, dst = sys.argv[1], sys.argv[2]
name = sys.argv[3] if len(sys.argv) > 3 else 'WEB_INDEX'
data = open(src, 'rb').read()
lines = []
for i in range(0, len(data), 96):
    chunk = data[i:i + 96]
    escaped = ''.join('\\%03o' % b if (b < 32 or b > 126 or b in (34, 92, 63)) else chr(b) for b in chunk)
    lines.append('"' + escaped + '"')
with open(dst, 'w', newline='\n') as f:
    f.write('/* Generated from %s by tools/embed.py; do not edit. */\n#ifndef %s_H\n#define %s_H\n'
            'static const char %s[] =\n' % (src, name, name, name) + '\n'.join(lines) + ';\n#endif\n')
