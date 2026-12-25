#!/usr/bin/env python3
"""Every text the Swift files ask for with T("...") stands in Strings.swift, each line there has four parts, and the {0} {1} values match."""
import pathlib, re, sys

here = pathlib.Path(__file__).resolve().parent
rows = (here / "Strings.swift").read_text(encoding="utf-8").split('#"""\n', 1)[1].split('\n"""#', 1)[0].split("\n")
table, bad = {}, []
for line in rows:
    part = line.split("|")
    if len(part) != 4:
        bad.append(f"not four parts: {line[:80]}")
        continue
    if part[0] in table:
        bad.append(f"twice: {part[0][:80]}")
    table[part[0]] = part[1:]
    want = sorted(re.findall(r"\{\d\}", part[0]))
    bad += [f"values differ: {part[0][:60]} -> {t[:60]}" for t in part[1:] if t and sorted(re.findall(r"\{\d\}", t)) != want]
used = set()
for f in sorted(here.glob("*.swift")):
    if f.name == "Strings.swift":
        continue
    code = f.read_text(encoding="utf-8")
    for m in re.finditer(r'\bT\("((?:\\.|[^"\\])*)"', code):
        text = m.group(1).replace('\\"', '"').replace("\\\\", "\\")
        used.add(text)
        if text not in table:
            bad.append(f"{f.name}: no translation: {text[:90]}")
    for m in re.finditer(r'\bL\("(?:\\.|[^"\\])*", "((?:\\.|[^"\\])*)"\)', code):      # L(Turkish, English) of the Video page; one with a value in it stays English
        text = m.group(1).replace('\\"', '"').replace("\\n", "⏎")
        if "\\(" not in text and f.name == "Views.swift" and text not in table:
            bad.append(f"{f.name}: no translation: {text[:90]}")
print("\n".join(bad) or f"check-strings: {len(used)} texts in use, all translated")
sys.exit(bool(bad))
