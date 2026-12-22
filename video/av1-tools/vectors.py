#!/usr/bin/env python3
"""Decodes the libaom / libvpx conformance vectors on the card (av1card: kernel VCN service, no VideoToolbox) and compares the MD5 of
every shown picture with the list the project publishes next to each stream. Nothing is installed.
  vectors.py DIR --card build/av1card [--ffmpeg FFMPEG] [--only TEXT] [--fetch-only]
DIR keeps the downloads (about 33 MB, only from the two projects' own buckets, each checked against vectors-sha256.txt).
Result per stream: OK (every picture right), REFUSED (left to software; the pictures before it were right), WRONG (a picture differs,
or one is missing without a refusal), FAILED (the service gave an error). After a failure a known good stream is decoded again: when
that fails too, or a decode does not end in time, the run STOPS (the engine is not asked again). The driver admits listed applications only: apps2.py --allow av1card, and the
tool's absolute path, before the run."""
import argparse, collections, hashlib, re, subprocess, sys, urllib.request
from pathlib import Path
BASE = {'av1': 'https://storage.googleapis.com/aom-test-data', 'vp9': 'https://storage.googleapis.com/downloads.webmproject.org/test_data/libvpx'}
HEX = re.compile(r'[0-9a-f]{32}\Z')

def fetch(root, sha, name):
    out = root / name
    if out.is_file() and hashlib.sha256(out.read_bytes()).hexdigest() == sha: return True
    out.parent.mkdir(parents=True, exist_ok=True)
    try:
        with urllib.request.urlopen(f"{BASE[name.split('/')[0]]}/{out.name}", timeout=60) as r: data = r.read()
    except OSError as e:
        print('download failed:', name, e); return False
    if hashlib.sha256(data).hexdigest() != sha: print('wrong SHA-256, not kept:', name); return False
    out.write_bytes(data); return True

def ivf_of(path, ffmpeg):
    with path.open('rb') as f:                         # by content: vp90-2-13-largescaling.ivf is a WebM file
        if f.read(4) == b'DKIF': return path
    out = path.with_name(path.name + '.ivf')
    if not out.is_file() or out.stat().st_size <= 32:  # 32 = only the header (a copy without -copyinkf of a stream that starts without a key frame)
        if not ffmpeg: return None
        if subprocess.run([ffmpeg, '-nostdin', '-v', 'error', '-y', '-i', str(path), '-map', '0:v:0', '-c', 'copy', '-copyinkf', '-f', 'ivf', str(out)]).returncode: return None
    return out

def reference(path):
    return [t[0] for t in (l.split() for l in path.read_text().splitlines()) if t and HEX.match(t[0])]

def judge(want, out, code):
    """(verdict, detail) from av1card's standard output"""
    got, word = [], ''
    for line in out.splitlines():
        t = line.split()
        if len(t) >= 2 and t[0].isdigit() and HEX.match(t[1]): got.append(t[1])
        elif not word and line.strip(): word = line.strip()
    bad = [i for i, (a, b) in enumerate(zip(want, got)) if a != b]
    n = f'{len(got)}/{len(want)}'
    if bad: return 'WRONG', f'{n} pictures, {len(bad)} differ, first {bad[0]}' + (f'; {word}' if word else '')
    if 'decode failed' in word: return 'FAILED', f'{n}; {word}'
    if word: return 'REFUSED', f'{n}; {word}'
    if len(got) != len(want) or code: return 'WRONG', f'{n} pictures, exit {code}, no reason given'
    return 'OK', n

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dir', type=Path); ap.add_argument('--card'); ap.add_argument('--ffmpeg'); ap.add_argument('--only', default='')
    ap.add_argument('--timeout', type=float, default=90); ap.add_argument('--fetch-only', action='store_true')
    a = ap.parse_args()
    rows = [l.split() for l in (Path(__file__).parent / 'vectors-sha256.txt').read_text().splitlines() if l and not l.startswith('#')]
    names = {n: s for s, n in rows}
    todo = [n for n in names if not n.endswith('.md5') and n + '.md5' in names and a.only in n and 'fuzz' not in n and 'invalid' not in n]
    ready = [n for n in todo if fetch(a.dir, names[n], n) and fetch(a.dir, names[n + '.md5'], n + '.md5')]
    print(f'{len(ready)} of {len(todo)} streams ready', flush=True)
    if a.fetch_only: return 0 if len(ready) == len(todo) else 1
    if not a.card: ap.error('--card is needed')
    def run(n):
        f = ivf_of(a.dir / n, a.ffmpeg)
        if f is None: return 'SKIPPED', 'no IVF (ffmpeg missing?)'
        p = subprocess.run([a.card, str(f)], capture_output=True, text=True, timeout=a.timeout)
        return judge(reference(a.dir / (n + '.md5')), p.stdout, p.returncode)
    count, canary, rc = collections.Counter(), {}, 0
    for n in ready:
        codec = n.split('/')[0]
        try:
            verdict, detail = run(n)
            count[codec, verdict] += 1
            print(f'{verdict:8} {n}  {detail}', flush=True)
            if re.search(r'session .* refused: -1$', detail) and codec not in canary:
                print('STOP: the driver did not let the tool in (av1card is not on the application list): nothing was tested'); rc = 2; break
            if verdict == 'OK': canary.setdefault(codec, n)
            elif verdict == 'FAILED':
                if codec not in canary: print('STOP: a decode failed before any stream was right'); rc = 2; break
                if run(canary[codec])[0] != 'OK': print('STOP: a stream that was right before fails now: the video engine is not asked again'); rc = 2; break
        except subprocess.TimeoutExpired:
            print(f'STOP: {n} did not end in {a.timeout:.0f} s: the video engine is not asked again'); rc = 2; break
    for (codec, verdict), n in sorted(count.items()): print(f'== {codec} {verdict}: {n}')
    return rc or (1 if any(v in ('WRONG', 'FAILED') for _, v in count) else 0)

if __name__ == '__main__': sys.exit(main())
