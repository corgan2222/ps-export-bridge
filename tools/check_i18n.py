"""Refuses a web page whose translations do not line up.

The page keeps its translations on one line, `var I18N = {...};`, a language code mapped to "strings" (English text
to translation) and "patterns" (English template from PATTERNS to translation). German is the reference: every
other language must have exactly its keys. Every template in PATTERNS needs an entry, every translated pattern the
same {placeholders} as its English template, and no translation may be empty.

    python tools/check_i18n.py web/index.html
"""

import json
import re
import sys

PREFIX = "var I18N = "
PLACEHOLDER = re.compile(r"\{\w+\}")
# One PATTERNS entry starts with ["<English template>", /regex/
TEMPLATE = re.compile(r'\["([^"]*\{\w+\}[^"]*)", /')


def problems(page: str) -> list:
    line = next((row for row in page.split("\n") if row.startswith(PREFIX)), None)
    if line is None:
        return ["no line starting with " + PREFIX]
    table = json.loads(line[len(PREFIX):].rstrip().rstrip(";"))
    ref = table.get("de")
    if ref is None:
        return ["no German entry, the reference"]
    found = []
    start = page.index("var PATTERNS = [")
    templates = set(TEMPLATE.findall(page[start:page.index("];", start)]))
    for t in sorted(templates ^ set(ref["patterns"])):
        found.append("pattern %r: in PATTERNS or in I18N.de.patterns, not in both" % t)
    for lang, entry in table.items():
        for group in ("strings", "patterns"):
            have, want = set(entry.get(group, {})), set(ref[group])
            for k in sorted(want - have):
                found.append("%s: %s lacks %r" % (lang, group, k))
            for k in sorted(have - want):
                found.append("%s: %s has %r, German does not" % (lang, group, k))
            for k, v in entry.get(group, {}).items():
                if not isinstance(v, str) or not v.strip():
                    found.append("%s: %s %r is empty" % (lang, group, k))
                elif group == "patterns" and sorted(PLACEHOLDER.findall(v)) != sorted(PLACEHOLDER.findall(k)):
                    found.append("%s: pattern %r has placeholders %s" % (lang, k, PLACEHOLDER.findall(v)))
    return found


if __name__ == "__main__":
    path = sys.argv[1] if len(sys.argv) > 1 else "web/index.html"
    found = problems(open(path, encoding="utf-8").read())
    if found:
        print("\n".join(found))
        sys.exit("%s: %d translation problems; every language under I18N needs each German key with a non-empty text, "
                 "a pattern also the placeholders of its English template" % (path, len(found)))
    print("%s: translations line up" % path)
