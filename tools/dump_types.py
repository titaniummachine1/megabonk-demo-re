import json, sys, io
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8')

from pathlib import Path
B = json.load(open(Path(__file__).resolve().parents[1] / 'rea' / 'il2cpp-linked.json', encoding='utf-8'))
NR = B['records'][0]['normalized_result']
types = NR['types']; methods = NR['methods']; addrs = NR['method_addresses']
rt = NR['return_types']; params = NR['parameters']; pt = NR['parameter_types']
fields = NR['fields']; ft = NR['field_types']

def find_type(name):
    out = []
    for i, t in enumerate(types):
        full = (t['namespace'] + '.' + t['name']) if t['namespace'] else t['name']
        if name.lower() == full.lower() or name.lower() == t['name'].lower():
            out.append(i)
    return out

def show_type(ti):
    t = types[ti]
    print('=' * 8, ti, (t['namespace'] + '.' + t['name']))
    for fi, f in enumerate(fields):
        if f['declaring_type'] == ti:
            print('  F', fi, ft[fi]['name'], f['name'])
    for mi, m in enumerate(methods):
        if m['declaring_type'] == ti:
            ps = []
            for pi in range(m.get('parameter_start', 0), m.get('parameter_start', 0) + m.get('parameter_count', 0)):
                ps.append(pt[pi]['name'] + ' ' + params[pi]['name'])
            a = addrs[mi]
            print('  M', mi, a.get('address'), '[' + str(a.get('state')) + ']', rt[mi]['name'], m['name'] + '(' + ', '.join(ps) + ')')

if __name__ == '__main__':
    for arg in sys.argv[1:]:
        idx = find_type(arg)
        if not idx:
            print('not found:', arg); continue
        for ti in idx:
            show_type(ti)
