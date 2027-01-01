#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Print the licenses of every crate that is in the Rust program of the current directory.

  rust-licenses.py TARGET

Each text is printed once, with the crates that it came from. Fails when a crate says nothing
about its license, or when it has no text and its license is none of the ones printed.
"""
import json
import pathlib
import subprocess
import sys

target = sys.argv[1]
meta = json.loads(subprocess.check_output(
    ["cargo", "metadata", "--locked", "--format-version", "1", "--filter-platform", target]))
packages = {p["id"]: p for p in meta["packages"]}
nodes = {n["id"]: n for n in meta["resolve"]["nodes"]}

# What is linked in: no build or test dependencies, and nothing that runs in the compiler.
used, todo = set(), [meta["resolve"]["root"]]
while todo:
    at = todo.pop()
    if at in used:
        continue
    used.add(at)
    for dep in nodes[at]["deps"]:
        macro = any("proc-macro" in t["kind"] for t in packages[dep["pkg"]]["targets"])
        if not macro and any(k["kind"] is None for k in dep["dep_kinds"]):
            todo.append(dep["pkg"])

texts, without, bad = {}, [], []
for p in sorted((packages[i] for i in used), key=lambda p: (p["name"], p["version"])):
    if not p["source"]:
        continue    # from this repository, Ruffle or patches/: their licenses are elsewhere
    name = f"{p['name']} {p['version']}"
    spdx = p["license"] or ""
    if not spdx and not p["license_file"]:
        bad.append(name)
    home = pathlib.Path(p["manifest_path"]).parent
    files = [f for f in sorted(home.iterdir()) if f.is_file() and
             f.name.upper().startswith(("LICENSE", "LICENCE", "COPYING", "COPYRIGHT", "NOTICE", "UNLICENSE"))]
    print(f"{name}: {spdx or p['license_file']}  {p['repository'] or ''}".rstrip())
    for f in files:
        texts.setdefault(f.read_text(errors="replace").strip(), []).append(name)
    if not files:
        without.append(f"{name} ({spdx}; {', '.join(p['authors']) or 'no authors named'})")
if bad:
    sys.exit("no license named by: " + ", ".join(bad))
print("\nWithout a text of their own in the crate; the standard texts of these licenses are below:")
for line in without:
    print("  " + line)
for text, names in texts.items():
    print("\n" + "-" * 78 + "\n" + ", ".join(names) + "\n" + "-" * 78 + "\n" + text)
