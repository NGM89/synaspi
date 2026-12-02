"""Estrae dagli header MIDL di UMDF 1.11 le interfacce COM: IID e ordine dei metodi (vtable).

Genera src/umdf/iface_table.c, usata dal livello UMDF per riconoscere le interfacce
richieste dal driver e per dare un nome a ogni chiamata non ancora implementata.
"""
import pathlib
import re
import sys

ref = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])
text = '\n'.join(p.read_text(errors='replace') for p in sorted(ref.glob('*.h')))

uuids = dict((m.group(2), m.group(1)) for m in re.finditer(r'MIDL_INTERFACE\("([0-9A-Fa-f-]{36})"\)\s*\n\s*(\w+)', text))
vtbls = {}
for m in re.finditer(r'typedef struct (\w+)Vtbl\s*\{(.*?)\}\s*\1Vtbl;', text, re.S):
    methods = re.findall(r'\(\s*STDMETHODCALLTYPE\s*\*\s*(\w+)\s*\)', m.group(2))
    vtbls[m.group(1)] = methods

names = sorted(n for n in vtbls if n in uuids)
def guid_c(u):
    a, b, c, d, e = u.split('-')
    by = [d[0:2], d[2:4]] + [e[i:i + 2] for i in range(0, 12, 2)]
    return '{0x%s, 0x%s, 0x%s, {%s}}' % (a, b, c, ', '.join('0x' + x for x in by))

with out.open('w') as f:
    f.write('/* Generato da tools/gen_umdf_tables.py: non modificare a mano. */\n#include "umdf/iface.h"\n\n')
    for n in names:
        f.write('static const char *const m_%s[] = {%s};\n' % (n, ', '.join('"%s"' % x for x in vtbls[n])))
    f.write('\nconst struct umdf_iface_info umdf_ifaces[] = {\n')
    for n in names:
        f.write('    {"%s", %s, %d, m_%s},\n' % (n, guid_c(uuids[n]), len(vtbls[n]), n))
    f.write('};\nconst int umdf_num_ifaces = %d;\n' % len(names))
print(f'{len(names)} interfacce, max {max(len(vtbls[n]) for n in names)} metodi')
