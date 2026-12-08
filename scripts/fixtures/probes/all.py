"""Usage: python3 all.py <work folder> <out dir>
Collects the probes of rounds 7 to 11 from the work folder they were written in: the council's probe
files, the probe files each round's report names, and the text lists with their \\n, \\t, \\0 and
\\xHH escapes (neon7 and trial write \\xHH as bytes). Writes each probe as <out dir>/<set>/<id>.html.
Add them to the fixtures with
    node scripts/fixtures/build-manifest.mjs html:probe:probe/r11:<out dir>"""
import glob, os, re, shutil, sys
WORK, OUT = sys.argv[1], sys.argv[2]

def lines(path, escapes):
    out = []
    for l in open(path, encoding='utf-8').read().split('\n'):
        if not l.strip():
            continue
        if escapes == 'bytes':
            b = l.replace('\\n', '\n').replace('\\t', '\t').replace('\\0', '\0').encode('utf-8')
            b = re.sub(rb'\\x([0-9a-fA-F]{2})', lambda m: bytes([int(m.group(1), 16)]), b)
            out.append(b.decode('utf-8'))
            continue
        if escapes:
            l = l.replace('\\n', '\n').replace('\\t', '\t').replace('\\0', '\0')
            l = re.sub(r'\\x([0-9a-fA-F]{2})', lambda m: chr(int(m.group(1), 16)), l)
        out.append(l)
    return out

sets = {}  # name -> list of (id, source path)
def add_text(name, items):
    os.makedirs(f'{OUT}/{name}', exist_ok=True)
    for i, t in enumerate(items, 1):
        p = f'{OUT}/{name}/{i}.html'
        open(p, 'w', encoding='utf-8').write(t)
        sets.setdefault(name, []).append((str(i), p))
def add_files(name, files):
    os.makedirs(f'{OUT}/{name}', exist_ok=True)
    for f in sorted(files, key=lambda f: [int(x) if x.isdigit() else x for x in re.split(r'(\d+)', os.path.basename(f))]):
        p = f'{OUT}/{name}/{os.path.basename(f)}'
        shutil.copyfile(f, p)
        sets.setdefault(name, []).append((os.path.basename(f)[:-5], p))

V = WORK + '/council/verify'
add_files('council', glob.glob(V + '/p*.html') + glob.glob(V + '/q*.html') + glob.glob(V + '/neon/n*.html'))
T = WORK + '/scratch/r7text'
for f in ['repro', 'probes-all', 'cases-flag', 'cases20', 'cases20b']:
    add_text('text-' + f, lines(f'{T}/{f}.txt', True))
A = WORK + '/scratch/attributes-r7'
for f in ['probes', 'limits']:
    add_text('attributes-' + f, lines(f'{A}/{f}.txt', False))
add_files('interpolation', glob.glob(WORK + '/scratch/interp-c7/probes/*.html'))
X = WORK + '/scratch/r7x'
for d in ['in', 'in5b', 'in67b', 'in8b', 'council', 'rx', 'nul', 'nul2', 'nul3', 'nul4', 'c4']:
    add_files('expressions-' + d, glob.glob(f'{X}/{d}/*.html'))
# Round 8
add_files('council-r2', glob.glob(V + '/r2/s*.html') + glob.glob(V + '/r2/g*.html') + glob.glob(V + '/r2/b1.html'))
T8 = WORK + '/scratch/r8text'
for f in ['repro', 'ns-all', 'style', 'style-edge', 'decl-nul', 'decl']:
    add_text('r8-text-' + f, lines(f'{T8}/{f}.txt', True))
for d in ['nul', 'pi']:
    add_files('r8-text-' + d, glob.glob(f'{T8}/{d}/*.html'))
for d in ['r8', 'r8g', 'r8e']:
    add_files('r8-expressions-' + d, glob.glob(f'{X}/{d}/*.html'))
for d in ['probes', 'probes-mrg', 'probes-edge']:
    add_files('r8-interpolation-' + d, glob.glob(f'{WORK}/scratch/interp-r8/{d}/*.html'))
# Round 9
add_files('council-r3', glob.glob(V + '/r3/t*.html'))
T9 = WORK + '/scratch/r9text'
add_text('r9-text-ns-void', lines(f'{T8}/ns-void.txt', True))
for f in ['style', 'ns-end', 'cross', 'prefixed', 'skel', 'case', 'eof']:
    add_text('r9-text-' + f, lines(f'{T9}/{f}.txt', True))
for d in ['r9', 'r9n']:
    add_files('r9-expressions-' + d, glob.glob(f'{X}/{d}/*.html'))
# Round 10
add_files('council-r4', glob.glob(V + '/r4/u*.html'))
for f in ['all', 'prefix', 'attr']:
    add_text('r10-text-' + f, lines(f'{WORK}/scratch/r10text/{f}.txt', True))
# Round 11
add_files('council-r5', glob.glob(V + '/r5/v*.html'))
T11 = WORK + '/scratch/r11text'
for f in ['prefix', 'nbsp', 'x0e', 'extra']:
    add_text('r11-text-' + f, lines(f'{T11}/{f}.txt', True))
for f in ['neon7', 'trial']:
    add_text('r11-text-' + f, lines(f'{T11}/{f}.txt', 'bytes'))
for f in ['all-ctor', 'inv', 'one', 'corpus-cases']:
    add_text('r11-text-ctor-' + f, lines(f'{T11}/ctor/{f}.txt', True))

print(f"{sum(len(s) for s in sets.values())} probes in {len(sets)} sets")
