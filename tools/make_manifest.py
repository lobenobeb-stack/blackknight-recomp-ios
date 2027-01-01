#!/usr/bin/env python3
"""Create private manifest.json locally (milestone 24). GPL-2.0-only.
Runs only on Gabe's PC after upstream build_generated.py: hashes his
main.dol and the generated TU set, counts functions, reads the DOL
entry point. Prints only counts/hashes -- never file contents, never
uploads anything. Generated code + GameData stay private/local.
Usage:
  python tools/make_manifest.py --dol <GameData/main.dol> \
    --generated-dir <upstream/generated> \
    --functions-json <upstream/out/RENE8P/functions.json> \
    --out <private-dir/manifest.json>
(--function-count N may replace --functions-json; both must agree.)"""
import argparse, hashlib, json, pathlib, struct, sys

def fail(msg): print(f"ERROR: {msg}", file=sys.stderr); return 1

def count_functions(path):
    data = json.loads(path.read_text())
    if isinstance(data, list): return len(data)
    if isinstance(data, dict):
        for key in ("functions", "function_starts", "starts"):
            if isinstance(data.get(key), (list, dict)):
                return len(data[key])
        return len(data)
    raise ValueError("unrecognized functions.json shape")

def generated_hash(root):
    files = sorted(p for p in root.rglob("*")
                   if p.is_file() and p.suffix in (".cpp", ".h", ".inc", ".cc"))
    if not any(p.suffix in (".cpp", ".cc") for p in files):
        return None, 0
    h = hashlib.sha256()
    for p in files:  # path+size+content: rename/truncate changes hash
        rel = p.relative_to(root).as_posix().encode()
        data = p.read_bytes()
        h.update(rel); h.update(b"\0")
        h.update(str(len(data)).encode()); h.update(b"\0"); h.update(data)
    return h.hexdigest(), len(files)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dol", required=True)
    ap.add_argument("--generated-dir", required=True)
    ap.add_argument("--functions-json")
    ap.add_argument("--function-count", type=int)
    ap.add_argument("--game-id", default="RENE8P")
    ap.add_argument("--out", required=True)
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    if a.game_id != "RENE8P": return fail("game_id must be RENE8P (USA only)")
    dol, gen, out = map(pathlib.Path, (a.dol, a.generated_dir, a.out))
    if out.exists() and not a.force:
        return fail("output exists; refusing to overwrite (use --force)")
    if not dol.is_file(): return fail("main.dol not found")
    if not gen.is_dir(): return fail("generated dir not found")
    raw = dol.read_bytes()
    if len(raw) < 0xE4: return fail("main.dol too small for DOL header")
    entry = struct.unpack(">I", raw[0xE0:0xE4])[0]  # DOL header entry
    if not (0x80000000 <= entry < 0x81800000 and entry % 4 == 0):
        return fail(f"implausible DOL entry_pc 0x{entry:08X}")
    count = a.function_count
    if a.functions_json:
        fj = pathlib.Path(a.functions_json)
        if not fj.is_file(): return fail("functions.json not found")
        try: counted = count_functions(fj)
        except Exception as e: return fail(f"functions.json: {e}")
        if count is not None and count != counted:
            return fail(f"function count mismatch: {count} vs {counted}")
        count = counted
    if not count: return fail("function_count missing/0 (pass --functions-json)")
    ghash, nfiles = generated_hash(gen)
    if ghash is None: return fail("no generated .cpp files in generated dir")
    man = {"game_id": a.game_id, "entry_pc": entry,
           "function_count": count, "placeholder": False,
           "dol_sha256": hashlib.sha256(raw).hexdigest(),
           "generated_sha256": ghash}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(man, indent=2, sort_keys=True) + "\n")
    print(f"OK manifest written: {out} entry=0x{entry:08X} "
          f"functions={count} generated_files={nfiles} "
          f"dol_sha256={man['dol_sha256'][:12]}... "
          f"generated_sha256={ghash[:12]}... (contents not printed)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
