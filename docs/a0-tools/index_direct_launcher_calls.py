#!/usr/bin/env python3
"""Index one bounded Ghidra listing; no target execution or decompilation."""
from pathlib import Path
import collections
import json
import re

out = Path.home() / 'twoyi-work/a0/evidence'
plt = {int(a, 16): name for a, name in re.findall(
    r'^([0-9a-f]+) <([^>]+)>:', (out / 'libtwoyi075-plt.dis').read_text(), re.M)}
lines = (out / 'libtwoyi075-launch-listing.txt').read_text().splitlines()
main = lines[:next(i for i, s in enumerate(lines) if s.startswith('INSTRUCTIONS')) + 1]
rows = []
selected = []
for i, s in enumerate(main):
    m = re.match(r'([0-9a-f]+): bl 0x([0-9a-f]+)$', s)
    if not m:
        continue
    target = int(m[2], 16) - 0x100000
    name = plt.get(target, '')
    rows.append(dict(va=m[1], target=hex(target), name=name))
    if re.search(r'exec|fork|spawn|socketpair|prctl|setenv|syscall|waitpid|dup2|pipe', name):
        selected.append(name + '\n' + '\n'.join(main[max(0, i-12):i+5]))
(out / 'libtwoyi075-second-stage-calls.json').write_text(json.dumps(rows, indent=2) + '\n')
(out / 'libtwoyi075-second-stage-calls-selected.txt').write_text('\n\n'.join(selected) + '\n')
print('main lines', len(main), 'direct callsites', len(rows))
print(collections.Counter(x['name'] or x['target'] for x in rows))
print('\n\n'.join(selected))
