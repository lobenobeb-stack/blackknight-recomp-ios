#!/usr/bin/env python3
"""Verify a private injected IPA (milestone 31). GPL-2.0-only.

Runs locally after tools/inject_private.py, before SideStore.
Checks structure only -- prints counts/sizes/hash prefixes, never
file contents. Refuses (exit 1) on: not a zip, !=1 .app, missing
executable/Info.plist, missing GameData/main.dol or
PrivateManifest.json, manifest region/placeholder/entry/function
count invalid, main.dol sha256 != manifest dol_sha256, any ISO/
disc image inside the IPA (no ISO importer, no disc in bundle),
unsafe/duplicate zip paths, missing or white/blank home-screen
icon (loose AppIcon*.png + Artwork/icon.png decoded, medieval
default or Gabe's override -- never white), plist-referenced icon
files absent from the bundle, invalid background header, and a
non-arm64/non-Mach-O executable. Optional --manifest cross-checks the external
manifest.json against the embedded PrivateManifest.json, and
--expect-functions pins the count (28819 for Gabe's USA build).
--json emits machine-readable diagnostics for the boot checklist.
"""
import argparse, hashlib, json, pathlib, plistlib, struct, sys, unicodedata, zipfile

# --- m46: generated-dylib Mach-O gate (keep in sync: inject+verify) ---
# The dlopen route only boots if the injected file is a real arm64
# MH_DYLIB for iOS exporting bkr_generated_module_info. A wrong-arch
# or macOS-platform file would fail dlopen on the phone with no
# useful message, so refuse it here on the PC instead.
def macho_dylib_info(data):
    import struct
    if len(data) < 32 or data[:4] != b"\xcf\xfa\xed\xfe":
        return "not a 64-bit Mach-O"
    cputype, _sub, filetype, ncmds, _sz = struct.unpack(
        "<IIIII", data[4:24])
    if cputype != 0x0100000C:
        return f"CPU type 0x{cputype:08x} is not arm64"
    if filetype != 6:
        return f"Mach-O filetype {filetype} is not MH_DYLIB (6)"
    off, platform = 32, None
    for _ in range(ncmds):
        if off + 8 > len(data):
            break
        cmd, cmdsize = struct.unpack("<II", data[off:off + 8])
        if cmdsize < 8:
            break
        if cmd == 0x32 and off + 12 <= len(data):
            platform = struct.unpack("<I", data[off + 8:off + 12])[0]
        elif cmd == 0x25:
            platform = 2
        off += cmdsize
    if platform is not None and platform != 2:
        return f"Mach-O platform {platform} is not iOS (2)"
    if "_bkr_generated_module_info" not in macho_exports(data):
        return "bkr_generated_module_info export missing (not in dyld export trie; string presence is not an export)"
    return None  # usable


def macho_exports(data):
    """Real dyld exports (m64): parse LC_DYLD_EXPORTS_TRIE /
    LC_DYLD_INFO_ONLY export trie; fall back to LC_SYMTAB defined
    external non-private symbols. Raw string presence proved
    nothing on Gabe's phone (16:48): the name was in the file as
    a private-extern string but dlsym found no export."""
    import struct
    exports=set()
    if len(data)<32: return exports
    ncmds=struct.unpack("<I",data[16:20])[0]
    off=32; trie=None; symtab=None
    for _ in range(ncmds):
        if off+8>len(data): break
        cmd,cmdsize=struct.unpack("<II",data[off:off+8])
        if cmdsize<8: break
        if cmd==0x80000033 and off+16<=len(data):  # LC_DYLD_EXPORTS_TRIE
            trie=struct.unpack("<II",data[off+8:off+16])
        elif cmd in (0x22,0x80000022) and off+48<=len(data):
            eo,es=struct.unpack("<II",data[off+40:off+48])
            if es: trie=(eo,es)
        elif cmd==0x2 and off+24<=len(data):  # LC_SYMTAB
            symtab=struct.unpack("<IIII",data[off+8:off+24])
        off+=cmdsize
    if trie:
        start,size=trie; end=min(len(data),start+size)
        def uleb(p):
            r=0;s=0
            while p<end:
                b=data[p];p+=1;r|=(b&0x7f)<<s
                if not b&0x80: break
                s+=7
            return r,p
        stack=[(start,"")]; seen=set()
        while stack:
            pos,prefix=stack.pop()
            if pos in seen or pos>=end: continue
            seen.add(pos)
            tsize,p=uleb(pos)
            if tsize: exports.add(prefix)
            p+=tsize
            if p>=end: continue
            nchild=data[p];p+=1
            for _ in range(nchild):
                z=data.find(b"\x00",p,end)
                if z<0: break
                label=data[p:z].decode("utf-8","replace");p=z+1
                delta,p=uleb(p)
                if delta: stack.append((start+delta,prefix+label))
        return exports
    if symtab:
        symoff,nsyms,stroff,strsize=symtab
        for i in range(nsyms):
            p=symoff+i*16
            if p+16>len(data): break
            n_strx,n_type,n_sect,_d,_v=struct.unpack("<IBBH Q".replace(" ",""),data[p:p+16])
            # defined (N_SECT) external, not private-extern (N_PEXT)
            if n_type&0x01 and (n_type&0x0e)==0x0e and not n_type&0x10 and n_strx<strsize:
                z=data.find(b"\x00",stroff+n_strx,stroff+strsize)
                if z>0: exports.add(data[stroff+n_strx:z].decode("utf-8","replace"))
    return exports


# --- PNG white/blank-icon check (keep in sync: inject + verify) ---
# Stdlib-only decode (non-interlaced, 8/16-bit). Returns
# (width, height, blank_fraction|None): fraction of sampled pixels
# that are near-white or fully transparent. None = undecodable
# shape (interlaced/sub-byte); callers warn, never silently pass a
# decodable white icon. Medieval default + Gabe's art are varied
# crimson/gold, far from the >=0.98 refusal line.
def png_info(data):
    import struct, zlib
    if len(data) < 33 or not data.startswith(b"\x89PNG\r\n\x1a\n"):
        return None
    pos, idat, plte, ihdr = 8, b"", None, None
    while pos + 8 <= len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        typ, chunk = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR": ihdr = chunk
        elif typ == b"PLTE": plte = chunk
        elif typ == b"IDAT": idat += chunk
        elif typ == b"IEND": break
        pos += 12 + ln
    if ihdr is None or len(ihdr) < 13:
        return None
    w, h, depth, ctype, _c, _f, inter = struct.unpack(">IIBBBBB", ihdr[:13])
    if w <= 0 or h <= 0:
        return None
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if chans is None or depth not in (8, 16) or inter or not idat:
        return (w, h, None)
    bpp = chans * (depth // 8)
    stride = w * bpp
    try:
        raw = zlib.decompress(idat)
    except Exception:
        return (w, h, None)
    if len(raw) < h * (stride + 1):
        return (w, h, None)
    step = max(1, (w * h) // 4096)
    blank = total = 0
    prev = bytearray(stride)
    for y in range(h):
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        ft = raw[y * (stride + 1)]
        for i in range(stride):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ft == 1: row[i] = (row[i] + a) & 0xFF
            elif ft == 2: row[i] = (row[i] + b) & 0xFF
            elif ft == 3: row[i] = (row[i] + (a + b) // 2) & 0xFF
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if pa <= pb and pa <= pc else b if pb <= pc else c
                row[i] = (row[i] + pr) & 0xFF
        prev = row
        for x in range(0, w, step):
            o = x * bpp
            px = [row[o + i * (depth // 8)] for i in range(chans)]
            if ctype == 3:
                if plte is None or px[0] * 3 + 2 >= len(plte): continue
                r, g, bl = plte[px[0] * 3:px[0] * 3 + 3]
                alpha = 255
            elif ctype == 0:
                r = g = bl = px[0]; alpha = 255
            elif ctype == 4:
                r = g = bl = px[0]; alpha = px[1]
            elif ctype == 2:
                r, g, bl = px; alpha = 255
            else:
                r, g, bl, alpha = px
            total += 1
            if alpha < 16 or (r >= 245 and g >= 245 and bl >= 245):
                blank += 1
    return (w, h, blank / total if total else None)

def fail(msg): print(f"ERROR: {msg}", file=sys.stderr); return 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ipa", required=True)
    ap.add_argument("--manifest")
    ap.add_argument("--expect-functions", type=int)
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--require-dylib", action="store_true",
                    help="error unless Frameworks/"
                         "BlackKnightGenerated.dylib is present and "
                         "usable (boot route b)")
    a = ap.parse_args()
    diag = {"ipa": str(a.ipa), "ok": False, "errors": [], "warnings": []}
    def err(m): diag["errors"].append(m)
    ipa = pathlib.Path(a.ipa)
    if not ipa.is_file():
        err("IPA not found")
    else:
        diag["ipa_bytes"] = ipa.stat().st_size
        try:
            z = zipfile.ZipFile(ipa)
        except zipfile.BadZipFile:
            err("not a zip/IPA")
            z = None
        if z is not None:
            with z:
                names = z.namelist()
                diag["entries"] = len(names)
                # NX pattern: no single zip entry >= 2 GiB
                # (AltServer/sideloader extraction limit; NX
                # ports split RomFS/shaders for this). Our
                # GameData stays per-file, dylib ~198 MB.
                diag["largest_entry_bytes"] = max(
                    (z.getinfo(n).file_size for n in names),
                    default=0)
                if diag["largest_entry_bytes"] >= 2 * 1024**3:
                    diag["warnings"].append(
                        "zip entry >= 2 GiB: sideloader "
                        "extraction may time out/fail")
                if len(names) != len(set(names)):
                    err("duplicate zip entries in IPA")
                # APFS folds case/normalisation at SideStore
                # extraction: Foo.bin + foo.bin in one bundle
                # means one game file silently overwrites the
                # other on the phone.
                folded = [unicodedata.normalize("NFC", n).casefold()
                          for n in names]
                if len(folded) != len(set(folded)):
                    err("case-colliding zip entries in IPA "
                        "(iPhone extraction would drop one)")
                for n in names:
                    parts = n.split("/")
                    if n.startswith("/") or ".." in parts:
                        err(f"unsafe zip path: {n}")
                    if n.lower().endswith((".iso", ".wbfs", ".rvz", ".wia",
                                            ".gcm", ".ciso")):
                        err(f"disc image inside IPA (forbidden): {n}")
                apps = sorted({n.split("/")[1] for n in names
                               if n.startswith("Payload/")
                               and n.count("/") >= 2
                               and n.split("/")[1].endswith(".app")})
                if len(apps) != 1:
                    err(f"expected one .app, found {apps}")
                else:
                    prefix = f"Payload/{apps[0]}/"
                    diag["app"] = apps[0]
                    game = [n for n in names
                            if n.startswith(prefix + "GameData/")
                            and not n.endswith("/")]
                    diag["gamedata_files"] = len(game)
                    diag["gamedata_bytes"] = sum(
                        z.getinfo(n).file_size for n in game)
                    diag["artwork"] = any(
                        n.startswith(prefix + "Artwork/background.")
                        for n in names)
                    if not diag["artwork"]:
                        diag["warnings"].append(
                            "no Artwork/background.* (gradient fallback)")
                    diag["artwork_icon"] = (
                        prefix + "Artwork/icon.png" in names or
                        prefix + "Artwork/icon.jpg" in names)
                    # m45 locally cross-compiled generated dylib.
                    diag["generated_dylib"] = (
                        prefix + "Frameworks/"
                        "BlackKnightGenerated.dylib" in names)
                    if diag["generated_dylib"]:
                        blob = z.read(
                            prefix + "Frameworks/"
                            "BlackKnightGenerated.dylib")
                        diag["generated_dylib_bytes"] = len(blob)
                        problem = macho_dylib_info(blob)
                        diag["generated_dylib_usable"] = \
                            problem is None
                        if problem:
                            err("BlackKnightGenerated.dylib is not "
                                f"usable on the phone: {problem}")
                    else:
                        diag["generated_dylib_usable"] = False
                        msg = ("no generated dylib: placeholder "
                               "build, Play will show \"Can't boot "
                               "yet\" (build it with tools/"
                               "build_generated_dylib.py, inject "
                               "with --require-dylib)")
                        if a.require_dylib:
                            err(msg)
                        else:
                            diag["warnings"].append(msg)
                    diag["icon_files"] = [
                        n[len(prefix):] for n in names
                        if n.startswith(prefix + "AppIcon")
                        and n.endswith(".png")]
                    if not diag["icon_files"]:
                        err("no AppIcon*.png in bundle "
                            "(white home-screen icon)")
                    # Decode icons: refuse white/blank, flag tiny.
                    diag["icon_blank_fraction"] = {}
                    for n in diag["icon_files"] + (
                            ["Artwork/icon.png"]
                            if prefix + "Artwork/icon.png" in names
                            else []):
                        info = png_info(z.read(prefix + n))
                        if info is None:
                            err(f"{n} is not a PNG (white/broken icon)")
                            continue
                        diag["icon_blank_fraction"][n] = info[2]
                        if info[0] < 120 or info[1] < 120:
                            err(f"{n} too small {info[0]}x{info[1]} "
                                "(white/blurry home-screen icon)")
                        if info[2] is None:
                            diag["warnings"].append(
                                f"{n}: PNG shape undecodable here, "
                                "white check skipped")
                        elif info[2] >= 0.98:
                            err(f"{n} is white/blank "
                                "(refusing white home-screen icon)")
                    for n in names:
                        if n.startswith(prefix + "Artwork/background."):
                            head = z.read(n)[:8]
                            ok = head.startswith(b"\xff\xd8\xff") \
                                if n.endswith(".jpg") else \
                                head.startswith(b"\x89PNG")
                            if not ok:
                                err(f"{n[len(prefix):]} header does not "
                                    "match its extension")
                    man = None
                    if prefix + "PrivateManifest.json" not in names:
                        err("PrivateManifest.json missing "
                            "(not an injected private IPA)")
                    else:
                        try:
                            man = json.loads(
                                z.read(prefix + "PrivateManifest.json"))
                        except Exception:
                            err("PrivateManifest.json is not valid JSON")
                    if man is not None:
                        diag["game_id"] = man.get("game_id")
                        diag["entry_pc"] = man.get("entry_pc")
                        diag["function_count"] = man.get("function_count")
                        diag["placeholder"] = man.get("placeholder")
                        if man.get("game_id") != "RENE8P":
                            err("game_id must be RENE8P")
                        if man.get("placeholder"):
                            err("placeholder build cannot boot")
                        fc = man.get("function_count")
                        if not isinstance(fc, int) or fc <= 0:
                            err("function_count missing/0")
                        elif a.expect_functions and fc != a.expect_functions:
                            err(f"function_count {fc} != expected "
                                f"{a.expect_functions}")
                        ep = man.get("entry_pc")
                        if not isinstance(ep, int) or not (
                                0x80000000 <= ep < 0x81800000) or ep & 3:
                            err(f"entry_pc implausible: {ep!r}")
                        for k in ("dol_sha256", "generated_sha256"):
                            v = man.get(k, "")
                            if len(v) != 64 or any(
                                    c not in "0123456789abcdef" for c in v):
                                err(f"{k} must be 64 lowercase hex")
                            else:
                                diag[k + "_prefix"] = v[:12]
                        if a.manifest:
                            ext = json.loads(
                                pathlib.Path(a.manifest).read_text())
                            for k in ("game_id", "entry_pc",
                                      "function_count", "dol_sha256",
                                      "generated_sha256", "placeholder"):
                                if ext.get(k) != man.get(k):
                                    err(f"embedded manifest {k} != "
                                        f"external manifest")
                    dol_name = prefix + "GameData/main.dol"
                    if dol_name not in names:
                        err("GameData/main.dol missing")
                    elif man is not None:
                        h = hashlib.sha256()
                        with z.open(dol_name) as f:
                            for chunk in iter(lambda: f.read(1 << 20), b""):
                                h.update(chunk)
                        diag["main_dol_bytes"] = z.getinfo(dol_name).file_size
                        if h.hexdigest() != man.get("dol_sha256"):
                            err("main.dol sha256 != manifest dol_sha256")
                    # Executable + Info.plist from the bundle root.
                    exe = None
                    if prefix + "Info.plist" not in names:
                        err("Info.plist missing")
                    else:
                        try:
                            plist = plistlib.loads(
                                z.read(prefix + "Info.plist"))
                            diag["bundle_id"] = plist.get(
                                "CFBundleIdentifier")
                            icons = (plist.get("CFBundleIcons", {})
                                     .get("CFBundlePrimaryIcon", {}))
                            diag["plist_icon_files"] = icons.get(
                                "CFBundleIconFiles", [])
                            diag["plist_icon_name"] = icons.get(
                                "CFBundleIconName")
                            if not diag["plist_icon_files"] and \
                                    not diag["plist_icon_name"]:
                                err("Info.plist has no CFBundleIcons "
                                    "(white home-screen icon)")
                            for base in diag["plist_icon_files"]:
                                if not any(
                                        prefix + base + suf in names
                                        for suf in (".png", "@2x.png",
                                                    "@3x.png")):
                                    err(f"Info.plist icon {base} has no "
                                        "file in bundle (white icon)")
                            exe = plist.get("CFBundleExecutable")
                        except Exception:
                            err("Info.plist does not parse")
                    if exe:
                        diag["executable"] = exe
                        if prefix + exe not in names:
                            err(f"executable {exe} missing from bundle")
                        else:
                            diag["executable_bytes"] = z.getinfo(
                                prefix + exe).file_size
                            # NX pattern: increased-memory
                            # entitlement rides in the ad-hoc
                            # placeholder signature; its key
                            # string is in the executable.
                            diag["increased_memory_limit"] = \
                                b"increased-memory-limit" in \
                                z.read(prefix + exe)
                            if not diag["increased_memory_limit"]:
                                diag["warnings"].append(
                                    "no increased-memory-limit "
                                    "entitlement in executable "
                                    "(older shell; Codemagic "
                                    "rebuild adds it, jetsam "
                                    "headroom stays default)")
                            head = z.read(prefix + exe)[:8]
                            # Mach-O 64 arm64: magic + CPU_TYPE_ARM64
                            # (0x0100000C, little-endian). Fat binary
                            # accepted only if an arm64 slice exists.
                            diag["executable_arm64"] = False
                            if head[:4] == b"\xcf\xfa\xed\xfe" and \
                                    len(head) == 8 and struct.unpack(
                                        "<I", head[4:8])[0] == 0x0100000C:
                                diag["executable_arm64"] = True
                            elif head[:4] in (b"\xca\xfe\xba\xbe",
                                              b"\xbe\xba\xfe\xca"):
                                blob = z.read(prefix + exe)[:4096]
                                diag["executable_arm64"] = \
                                    struct.pack(">I", 0x0100000C) in blob or \
                                    struct.pack("<I", 0x0100000C) in blob
                            if not diag["executable_arm64"]:
                                err("executable is not arm64 Mach-O "
                                    "(wrong-arch or synthetic IPA)")
    diag["ok"] = not diag["errors"]
    if a.json:
        print(json.dumps(diag, indent=2, sort_keys=True))
    else:
        for w in diag["warnings"]:
            print(f"WARN: {w}")
        for e in diag["errors"]:
            print(f"ERROR: {e}", file=sys.stderr)
        if diag["ok"]:
            print(f"OK private IPA verified: app={diag.get('app')} "
                  f"functions={diag.get('function_count')} "
                  f"entry=0x{diag.get('entry_pc', 0):08x} "
                  f"gamedata_files={diag.get('gamedata_files')} "
                  f"ipa_bytes={diag.get('ipa_bytes')} "
                  f"(contents not printed)")
    return 0 if diag["ok"] else 1

if __name__ == "__main__":
    raise SystemExit(main())
