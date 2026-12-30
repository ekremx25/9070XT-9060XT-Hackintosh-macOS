# Runs the Metal tests on the card against two bundles that are not installed (one process a test) and compares.
import subprocess, sys, os, re
exe, old, new, out = sys.argv[1:5]
pool = (0, 0, 0, 0)
def run(t, b):
    global pool
    env = dict(os.environ, N48_BUNDLE=b, N48_IBPOOL_LOG='1')
    try: r = subprocess.run([exe, t], env=env, capture_output=True, text=True, errors='replace', timeout=180)
    except subprocess.TimeoutExpired: return 'TIMEOUT', ''
    m = re.search(r'^(PASS|FAIL|SKIP) .*$', r.stdout, re.M)
    if t == 'big_command_buffers' and b == new:
        p = re.findall(r'n48 ibpool: reused (\d+) made (\d+) kept (\d+) dropped (\d+)', r.stderr)
        if p: pool = tuple(map(int, p[-1]))
    return (m[1] if m else 'CRASH %d' % r.returncode), (m[0] if m else r.stderr[-200:])
tests = subprocess.run([exe, 'list'], capture_output=True, text=True).stdout.split()
assert len(tests) >= 80, len(tests)
slots = wind = ''; worse = []; n = {'old': 0, 'new': 0}
with open(out, 'w') as f:
    for t in tests:
        a, b = run(t, old), run(t, new)
        n['old'] += a[0] == 'PASS'; n['new'] += b[0] == 'PASS'
        f.write('%-28s eski %-8s yeni %-8s | %s | %s\n' % (t, a[0], b[0], a[1], b[1])); f.flush()
        if a[0] == 'PASS' and b[0] != 'PASS': worse.append(t)
        if t == 'kernel_stage_in_slots': print('kose girisleri: eski', a[1], '| yeni', b[1]); slots = b[0]
        if t == 'm3_tess_winding': print('yama yonu: eski', a[1], '| yeni', b[1]); wind = b[0]
        if t == 'big_command_buffers': print('buyuk komut listesi: eski', a[1], '| yeni', b[1])
print('kart testleri: %d test, eski surucu %d, yeni surucu %d gecti' % (len(tests), n['old'], n['new']))
if worse: print('YENIDE BOZULAN:', ' '.join(worse))
assert slots, 'kernel_stage_in_slots kosmadi'
if wind != 'PASS': print('DIKKAT: yama yonu testi gecmedi; bu ciktiyi gonderin')
used = pool[0] >= 40 and pool[0] > pool[1]
print('komut parcasi havuzu: yeniden kullanilan %d, yeni ayrilan %d, saklanan %d, tasan %d ->' % pool, 'CALISIYOR' if used else 'CALISMIYOR')
sys.exit(1 if worse or n['new'] < 70 or not used or slots != 'PASS' else 0)
