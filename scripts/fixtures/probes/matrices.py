"""Usage: python3 matrices.py <work folder> <out dir>
Collects the council's round 3, 4 and 5 matrices from the work folder they were written in: Sol's
cases.json, matrix.json and focused.json rows and its targeted and followup files, and Neon's case
files. Writes each input as <out dir>/<matrix>/<name>.html. Add them to the fixtures with
    node scripts/fixtures/build-manifest.mjs html:matrix:matrix:<out dir>"""
import glob, json, os, shutil, sys
C, OUT = sys.argv[1] + '/council', sys.argv[2]
sets = {}
os.makedirs(OUT + '/sol')
cases = json.load(open(C + '/sol-r3/cases.json'))
for name, src in cases.items():
    p = f'{OUT}/sol/{name}.html'
    open(p, 'w', encoding='utf-8').write(src)
    sets.setdefault('sol-r3 cases.json', []).append((name, p))
for sub, pattern in [('neon-cases', 'cases/*.html'), ('neon-cases2', 'cases2/*.html'), ('neon-cases3', 'cases3/*.html'), ('neon-top', '*.html')]:
    os.makedirs(f'{OUT}/{sub}')
    for f in sorted(glob.glob(f'{C}/neon-r3/{pattern}')):
        p = f'{OUT}/{sub}/{os.path.basename(f)}'
        shutil.copyfile(f, p)
        sets.setdefault('neon-r3 ' + sub[5:], []).append((os.path.basename(f)[:-5], p))
os.makedirs(OUT + '/sol-r4')
for name, src in json.load(open(C + '/sol-r4/cases.json')).items():
    p = f'{OUT}/sol-r4/{name}.html'
    open(p, 'w', encoding='utf-8').write(src)
    sets.setdefault('sol-r4 cases.json', []).append((name, p))
for sub, pattern in [('sol-r4-targeted', 'sol-r4/targeted/*.html'), ('sol-r4-followup', 'sol-r4/followup/*.html'),
                     ('neon-r4-cases', 'neon-r4/cases/*.html'), ('neon-r4-deep', 'neon-r4/cases-deep/*.html'), ('neon-r4-style-attr', 'neon-r4/cases-style-attr/*.html')]:
    os.makedirs(f'{OUT}/{sub}')
    for f in sorted(glob.glob(f'{C}/{pattern}')):
        p = f'{OUT}/{sub}/{os.path.basename(f)}'
        shutil.copyfile(f, p)
        sets.setdefault(sub.replace('-r4-', '-r4 ', 1), []).append((os.path.basename(f)[:-5], p))
os.makedirs(OUT + '/sol-r5')
sol5 = json.load(open(C + '/sol-r5/matrix.json'))['rows']
# Row names differ only in case for 28 matrix.json rows and 36 focused.json rows, and this file system
# ignores case, so each row's file name starts with its index.
for i, (name, row) in enumerate(sol5.items()):
    p = f'{OUT}/sol-r5/{i:04d}-{name}.html'
    open(p, 'w', encoding='utf-8').write(row['source'])
    sets.setdefault('sol-r5 matrix.json', []).append((name, p))
os.makedirs(OUT + '/sol-r5-focused')
sol5f = json.load(open(C + '/sol-r5/focused.json'))['rows']
for i, (name, row) in enumerate(sol5f.items()):
    p = f'{OUT}/sol-r5-focused/{i:04d}-{name}.html'
    open(p, 'w', encoding='utf-8').write(row['source'])
    sets.setdefault('sol-r5 focused.json', []).append((name, p))
for sub, pattern in [('sol-r5-followup', 'sol-r5/followup/*.html'), ('neon-r5-cases', 'neon-r5/cases/*.html'), ('neon-r5-cases-v2', 'neon-r5/cases-v2/*.html')]:
    os.makedirs(f'{OUT}/{sub}')
    for f in sorted(glob.glob(f'{C}/{pattern}')):
        p = f'{OUT}/{sub}/{os.path.basename(f)}'
        shutil.copyfile(f, p)
        sets.setdefault(sub.replace('-r5-', '-r5 ', 1), []).append((os.path.basename(f)[:-5], p))
print(f"{sum(len(s) for s in sets.values())} inputs in {len(sets)} matrices")
