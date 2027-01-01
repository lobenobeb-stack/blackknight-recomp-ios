#!/usr/bin/env python3
"""Local private injection (m20, icon swap m32): unsigned IPA + Gabe's private dir ->
private IPA. Runs only on Gabe's PC; uploads nothing. No ISO importer:
the app never picks files, GameData/Artwork are embedded here.
Private dir layout: GameData/main.dol (+files), optional
Artwork/background.jpg|png + icon.png|jpg, manifest.json {game_id, entry_pc,
function_count, dol_sha256, generated_sha256, placeholder:false}.
Refuses to overwrite, unsafe paths/symlinks, wrong region,
placeholder builds, disc images in GameData, white/blank icon.
Artwork names are canonicalised (Background.JPG -> background.jpg,
Icon.PNG -> icon.png, Icon.JPG -> icon.jpg) so the launcher always
finds Gabe's medieval background/icon override; without them the
bundled medieval crimson/gold background gradient + icon stay.
The same supplied picture can be both background.jpg and icon.jpg:
if icon.png|jpg is missing but background.jpg|png is present, the
background automatically becomes the icon source too (m45: Gabe's
background existed, icon.jpg did not, so the default icon shipped
and artwork_icon was false). A JPEG icon is centre-cropped square
and converted to PNG here
(needs Pillow: pip install pillow) because iOS loose AppIcon
files must be PNG. Artwork is private/local, never committed. Output is written to
a temp file and renamed only after self-verification, so a failed
run never leaves a corrupt IPA blocking the retry.
"""
import argparse, hashlib, json, os, pathlib, plistlib, sys, unicodedata, zipfile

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
    ap.add_argument("--private-dir", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--require-dylib", action="store_true",
                    help="refuse unless Generated/"
                         "BlackKnightGenerated.dylib is present and "
                         "a usable arm64 iOS dylib (boot route b)")
    a = ap.parse_args()
    ipa, priv, out = map(pathlib.Path, (a.ipa, a.private_dir, a.out))
    if out.exists(): return fail("output exists; refusing to overwrite")
    if not ipa.is_file(): return fail("IPA not found")
    # Case-insensitive private-dir lookup (Windows extraction
    # case varies); bundle names are canonicalised below to the
    # exact paths the phone opens.
    def find_child(parent, name):
        exact = parent / name
        if exact.exists():
            return exact
        if parent.is_dir():
            for q in parent.iterdir():
                if q.name.lower() == name.lower():
                    return q
        return exact
    dol = find_child(find_child(priv, "GameData"), "main.dol")
    man_p = priv / "manifest.json"
    if not dol.is_file(): return fail("GameData/main.dol missing")
    if not man_p.is_file(): return fail("manifest.json missing")
    man = json.loads(man_p.read_text())
    if man.get("game_id") != "RENE8P": return fail("game_id must be RENE8P")
    if man.get("placeholder"): return fail("placeholder build cannot boot")
    if not isinstance(man.get("function_count"), int) or \
            man["function_count"] <= 0:
        return fail("function_count missing/0")
    ep = man.get("entry_pc")
    if not isinstance(ep, int) or not (0x80000000 <= ep < 0x81800000) \
            or ep & 3:
        return fail(f"entry_pc implausible: {ep!r}")
    for k in ("dol_sha256", "generated_sha256"):
        v = man.get(k, "")
        if len(v) != 64 or any(c not in "0123456789abcdef" for c in v):
            return fail(f"{k} must be 64 lowercase hex")
    digest = hashlib.sha256(dol.read_bytes()).hexdigest()
    if man.get("dol_sha256") != digest:
        return fail("dol_sha256 mismatch: manifest does not match main.dol")
    files = []  # (source path, bundle-relative name)
    empty_dirs = []  # GameData dirs with no files (FST dir entries)
    priv_resolved = priv.resolve()
    for sub in ("GameData", "Artwork", "Generated"):
        root = find_child(priv, sub)
        if root.is_dir():
            for p in sorted(root.rglob("*")):
                if sub == "GameData" and p.is_dir() and \
                        not p.is_symlink() and \
                        not any(q.is_file() for q in p.rglob("*")):
                    # Preserve empty disc directories: zip file
                    # entries alone would drop them, and the
                    # synthesized FST would lack the dir entry
                    # the guest DVD library may look up.
                    rel_dir = p.relative_to(priv).as_posix()
                    parts = rel_dir.split("/")
                    parts[0] = "GameData"
                    if len(parts) > 1 and parts[1].lower() == "files":
                        parts[1] = "files"
                    empty_dirs.append("/".join(parts) + "/")
                    continue
                if p.is_symlink() or not p.is_file():
                    if p.is_symlink():
                        return fail(f"symlink in private dir: {p.name}")
                    continue
                if priv_resolved not in p.resolve().parents:
                    return fail(f"private file escapes private dir: {p.name}")
                rel = p.relative_to(priv).as_posix()
                # Canonicalise the names the phone looks up
                # exactly: Windows is case-insensitive, so
                # gamedata/MAIN.DOL or GameData/Files/ would
                # inject fine here but miss on iOS, whose
                # bundle lookup is by exact path. Disc-file
                # names below files/ keep disc case (guest
                # lookup is case-insensitive; disc_fs folds).
                _parts = rel.split("/")
                _parts[0] = {"gamedata": "GameData",
                             "artwork": "Artwork",
                             "generated": "Generated"}.get(
                                 _parts[0].lower(), _parts[0])
                if _parts[0] == "GameData" and len(_parts) > 1:
                    if len(_parts) == 2 and \
                            _parts[1].lower() == "main.dol":
                        _parts[1] = "main.dol"
                    elif _parts[1].lower() == "files":
                        _parts[1] = "files"
                rel = "/".join(_parts)
                if ".." in rel.split("/"): return fail(f"unsafe path {rel}")
                if rel.lower().endswith((".iso", ".wbfs", ".rvz", ".wia",
                                          ".gcm", ".ciso")):
                    return fail(f"disc image in private dir (forbidden): {rel}")
                # Canonicalise artwork names the launcher looks up.
                low = rel.lower()
                if low in ("artwork/background.jpg",
                           "artwork/background.jpeg"):
                    rel = "Artwork/background.jpg"
                elif low == "artwork/background.png":
                    rel = "Artwork/background.png"
                elif low == "artwork/icon.png":
                    rel = "Artwork/icon.png"
                elif low in ("artwork/icon.jpg", "artwork/icon.jpeg"):
                    rel = "Artwork/icon.jpg"
                # m45: locally cross-compiled private generated
                # dylib -> Frameworks/ (dlopen route, no upload).
                if low.startswith("generated/dylib-build/"):
                    continue  # local object cache, never injected
                if low == "generated/blackknightgenerated.dylib":
                    rel = "Frameworks/BlackKnightGenerated.dylib"
                elif rel.startswith("Generated/"):
                    return fail(f"unexpected Generated file: {rel} "
                                "(only BlackKnightGenerated.dylib)")
                files.append((p, rel))
    has_dylib = any(rel == "Frameworks/BlackKnightGenerated.dylib"
                    for _p, rel in files)
    if a.require_dylib and not has_dylib:
        return fail("--require-dylib: Generated/"
                    "BlackKnightGenerated.dylib missing from the "
                    "private dir. Build it first: python tools\\"
                    "build_generated_dylib.py (auto-locates your "
                    "generated code; nothing uploads), then "
                    "re-inject. Without it the IPA shows "
                    "\"Can't boot yet\".")
    if not has_dylib:
        print("WARNING: no generated dylib in private dir -- this "
              "IPA has no game code linked and will show "
              "\"Can't boot yet\" on Play. Build it with "
              "tools/build_generated_dylib.py and re-inject with "
              "--require-dylib for the boot route.",
              file=sys.stderr)
    for _p, rel in files:
        if rel == "Frameworks/BlackKnightGenerated.dylib":
            problem = macho_dylib_info(_p.read_bytes())
            if problem:
                return fail("BlackKnightGenerated.dylib is not "
                            f"usable on the phone: {problem} "
                            "(rebuild it with tools/"
                            "build_generated_dylib.py)")
    bundle_names = [rel for _p, rel in files]
    if len(bundle_names) != len(set(bundle_names)):
        return fail("duplicate bundle names after artwork canonicalisation")
    # APFS/SideStore extraction folds case (and Unicode
    # normalisation): GameData/files/Foo.bin + foo.bin would
    # collide on the phone and one file would silently win.
    folded = [unicodedata.normalize("NFC", n).casefold()
              for n in bundle_names + empty_dirs]
    if len(folded) != len(set(folded)):
        return fail("bundle names collide case-insensitively "
                    "(would overwrite each other on iPhone)")
    for _p, rel in files:
        if rel.startswith("Artwork/background.") or rel == "Artwork/icon.jpg":
            head = _p.read_bytes()[:8]
            ok = head.startswith(b"\xff\xd8\xff") if rel.endswith(".jpg") \
                else head.startswith(b"\x89PNG")
            if not ok:
                return fail(f"{rel} header does not match its extension")
    with zipfile.ZipFile(ipa) as zin:
        names = zin.namelist()
        apps = sorted({n.split("/")[1] for n in names
                       if n.startswith("Payload/") and n.count("/") >= 2
                       and n.split("/")[1].endswith(".app")})
        if len(apps) != 1: return fail(f"expected one .app, found {apps}")
        prefix = f"Payload/{apps[0]}/"
        if any(n.startswith(prefix + "GameData/") for n in names):
            return fail("IPA already contains GameData; start from clean IPA")
        if any(n.startswith(prefix + "Artwork/") for n in names) or \
                prefix + "PrivateManifest.json" in names:
            return fail("IPA already injected (Artwork/PrivateManifest); "
                        "start from clean IPA")
        if len(names) != len(set(names)):
            return fail("clean IPA has duplicate zip entries")
        # Gabe's own icon (m32): Artwork/icon.png replaces the default
        # medieval AppIcon files and Info.plist is pointed at the
        # loose PNGs (dropping CFBundleIconName/Assets.car lookup),
        # so the home-screen icon is his, not white/default. Without
        # icon.png the bundled medieval icon stays.
        icon_src = next((p for p, rel in files
                         if rel == "Artwork/icon.png"), None)
        icon_jpg = next((p for p, rel in files
                         if rel == "Artwork/icon.jpg"), None)
        # m45 fallback: no icon file, but Gabe supplied background
        # artwork -- use that picture as the icon source as well,
        # and write Artwork/icon.jpg into the bundle so the
        # launcher header + verifier see artwork_icon true.
        icon_from_background = False
        if icon_src is None and icon_jpg is None:
            bg = next((p for p, rel in files
                       if rel in ("Artwork/background.jpg",
                                  "Artwork/background.png")), None)
            if bg is not None:
                icon_jpg = bg
                icon_from_background = True
        icon_bytes = icon_src.read_bytes() if icon_src else None
        if icon_bytes is None and icon_jpg is not None:
            # Gabe's supplied artwork is a JPEG; iOS AppIcon files
            # must be PNG, so centre-crop square + convert locally.
            try:
                from PIL import Image
                import io
                img = Image.open(icon_jpg).convert("RGB")
                side = min(img.size)
                if side < 120:
                    return fail(f"icon source {icon_jpg.name} too small {img.size}"
                                " (need >=120x120, 1024x1024 best)")
                x = (img.width - side) // 2
                y = (img.height - side) // 2
                img = img.crop((x, y, x + side, y + side)).resize(
                    (1024, 1024), Image.LANCZOS)
                buf = io.BytesIO(); img.save(buf, "PNG")
                icon_bytes = buf.getvalue()
            except ImportError:
                return fail("icon artwork needs Pillow to become "
                            "the PNG home-screen icon: pip install "
                            "pillow, then rerun (or supply icon.png)")
            except Exception as e:
                return fail(f"icon source {icon_jpg.name} unreadable: {e}")
        if icon_bytes is not None:
            info = png_info(icon_bytes)
            if info is None:
                return fail("Artwork/icon.png is not a PNG")
            if info[0] < 120 or info[1] < 120:
                return fail(f"Artwork/icon.png too small {info[0]}x{info[1]}"
                            " (need >=120x120, 1024x1024 best)")
            if info[2] is not None and info[2] >= 0.98:
                return fail("Artwork/icon.png is white/blank "
                            "(refusing white home-screen icon)")
        icon_names = ["AppIcon60x60@2x.png", "AppIcon60x60@3x.png",
                      "AppIcon76x76@2x.png", "AppIcon83.5x83.5@2x.png"]
        skip = set()
        patched_plist = None
        if icon_bytes is not None:
            skip = {prefix + n for n in icon_names}
            skip.add(prefix + "Info.plist")
            try:
                plist = plistlib.loads(zin.read(prefix + "Info.plist"))
                for key, files_ in (
                        ("CFBundleIcons", ["AppIcon60x60"]),
                        ("CFBundleIcons~ipad",
                         ["AppIcon76x76", "AppIcon83.5x83.5"])):
                    plist[key] = {"CFBundlePrimaryIcon": {
                        "CFBundleIconFiles": files_}}
                patched_plist = plistlib.dumps(plist)
            except Exception:
                # Without the plist patch iOS may keep the catalog
                # icon; fail loudly instead of shipping the wrong one.
                return fail("Info.plist unparseable; cannot swap icon")
        tmp = out.with_name(out.name + ".tmp")
        if tmp.exists(): return fail(f"temp output exists: {tmp.name}")
        try:
            with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as zout:
                for item in zin.infolist():
                    if item.filename in skip:
                        continue
                    zout.writestr(item, zin.read(item.filename))
                if icon_bytes is not None:
                    for n in icon_names:
                        zout.writestr(prefix + n, icon_bytes)
                    if icon_from_background:
                        # Same picture as Artwork/icon.jpg so the
                        # launcher header icon is Gabe's art too.
                        zout.writestr(prefix + "Artwork/icon.jpg",
                                      icon_jpg.read_bytes()
                                      if icon_jpg.suffix.lower()
                                      in (".jpg", ".jpeg")
                                      else icon_bytes)
                    if patched_plist is not None:
                        zout.writestr(prefix + "Info.plist", patched_plist)
                for d in empty_dirs:
                    zout.writestr(prefix + d, b"")
                for p, rel in files:
                    zout.write(p, prefix + rel)
                zout.writestr(prefix + "PrivateManifest.json",
                              json.dumps(man, sort_keys=True))
            with zipfile.ZipFile(tmp) as z:  # verify what we wrote
                names = z.namelist()
                for need in ("GameData/main.dol", "PrivateManifest.json"):
                    if prefix + need not in names:
                        tmp.unlink(missing_ok=True)
                        return fail(f"written IPA missing {need}")
                if icon_bytes is not None and \
                        prefix + "AppIcon60x60@2x.png" not in names:
                    tmp.unlink(missing_ok=True)
                    return fail("written IPA missing swapped icon")
                if len(names) != len(set(names)):
                    tmp.unlink(missing_ok=True)
                    return fail("written IPA has duplicate entries")
                folded = [unicodedata.normalize("NFC", n).casefold()
                          for n in names]
                if len(folded) != len(set(folded)):
                    tmp.unlink(missing_ok=True)
                    return fail("written IPA has case-colliding "
                                "entries (iPhone would drop one)")
            os.replace(tmp, out)
        except BaseException:
            tmp.unlink(missing_ok=True)
            raise
    print(f"OK private IPA written: {out} ({len(files)} private files, "
          f"icon={'yours (from background)' if icon_from_background else 'yours' if icon_bytes else 'default medieval'}, background={'yours' if any(r.startswith('Artwork/background.') for _p, r in files) else 'medieval gradient'}, "
          f"generated_dylib={'yes' if has_dylib else 'NO (will not boot)'}, "
          f"contents not printed)")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
