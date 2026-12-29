# make-packages: nexplay for PCs and boards, ready to unpack and run.
#   python -I tools/make-packages.py <parts>        after build.sh, tools/get-pi-parts.py <parts> and, for Linux, tools/build-sdl2.py
#   build/nexplay-windows-x86_64.zip     the player, SDL2.dll, and pi-qemu (the Pi's programs) from build/pi-qemu
#   build/nexplay-linux-x86_64.tar.gz    the player, an SDL2 for machines without one, and pi-qemu with Alpine's qemu
#   build/nexplay-linux-x86.tar.gz       (32-bit) the player: no qemu is made for these PCs any more
#   build/nexplay-linux-arm64.tar.gz, -armhf.tar.gz   the player and an SDL2: a board runs the Pi's programs itself
# Nothing in them comes from a console, and no ROMs. THIRD-PARTY.md, in each, says what is other people's, under what licence
# and where its source is: when the parts change, so must it (this stops if a version isn't in it).
import glob, gzip, io, json, os, posixpath, struct, sys, tarfile, time, zipfile

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
parts = sys.argv[1]
rd = lambda p: open(p, "rb").read()
one = lambda p: (glob.glob(os.path.join(parts, p)) or sys.exit("no " + p + " in " + parts))[0]
SDL = "SDL 2.32.10"

# ---- the parts ----
def debian():                                                             # a .deb is an ar of tars
    b, i, out = rd(one("debian/libc6_*_armhf.deb")), 8, {}
    while i < len(b):
        name, size = b[i:i+16].decode().strip().rstrip("/"), int(b[i+48:i+58])
        if name.startswith("data.tar"):
            for m in (t := tarfile.open(fileobj=io.BytesIO(b[i+60:i+60+size]))):
                f = m.name.split("/")[-1]
                if m.isfile() and f in ("ld-linux-armhf.so.3", "libc.so.6", "libm.so.6", "copyright"): out[f] = t.extractfile(m).read()
        i += 60 + size + (size & 1)
    assert len(out) == 4, "libc6 isn't as expected"
    return out

def needed(b):                                                            # an ELF64's DT_NEEDED
    ph, n = struct.unpack_from("<Q", b, 32)[0], struct.unpack_from("<H", b, 56)[0]
    seg = [struct.unpack_from("<IIQQQQQQ", b, ph + 56 * i) for i in range(n)]
    dyn = next(s for s in seg if s[0] == 2)
    tags = [struct.unpack_from("<QQ", b, dyn[2] + 16 * i) for i in range(dyn[5] // 16)]
    v = next(v for k, v in tags if k == 5); st = next(v - s[3] + s[2] for s in seg if s[0] == 1 and s[3] <= v < s[3] + s[5])
    return [b[st+v:b.index(b"\0", st+v)].decode() for k, v in tags if k == 1]

def alpine():                                                             # qemu and just the libraries it loads
    F, L = {}, {}
    for a in glob.glob(os.path.join(parts, "alpine/*.apk")):
        t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(rd(a))), ignore_zeros=True)
        for m in t:
            if m.isfile(): F[m.name] = (t.extractfile(m).read(), os.path.basename(a))
            elif m.issym(): L[m.name] = posixpath.normpath(posixpath.join("/" + posixpath.dirname(m.name), m.linkname)).lstrip("/")
    def find(so):
        for d in ("lib", "usr/lib"):
            n = d + "/" + so
            while n in L: n = L[n]
            if n in F: return n
        sys.exit("Alpine's packages have no " + so)
    seen, todo = {"qemu-system-arm": "usr/bin/qemu-system-arm", "ld-musl-x86_64.so.1": find("ld-musl-x86_64.so.1")}, ["usr/bin/qemu-system-arm"]
    while todo:
        for so in needed(F[todo.pop()][0]):
            if so not in seen and so != "libc.musl-x86_64.so.1": seen[so] = find(so); todo.append(seen[so])
    return {k: F[v][0] for k, v in seen.items()}, {F[v][1] for v in seen.values()}

WRAP = b"""#!/bin/sh
# Alpine Linux's qemu, with its own C library beside it, so it runs on any 64-bit PC's Linux
d=$(dirname "$0")/host
exec "$d/ld-musl-x86_64.so.1" --library-path "$d" "$d/qemu-system-arm" "$@"
"""
README = """nexplay: ZX Spectrum Next games (.nex) on {os}.  https://github.com/doohan-a/nexplay

{run}

Esc, Home or F5 pauses a game (its speed, the picture, QUIT GAME). F11: full screen or window. F3: the CPU's speed.
F9: the sound of a loading tape, on or off (NextZXOS's TZX and Pi audio loaders).
F1 lets the mouse go, a click takes it.{f2}
Some games need the Sinclair 48K ROM: put it here, or beside the game, as 48.rom.
{pi}
{sdl}
Keys, options and the rest: https://github.com/doohan-a/nexplay/blob/main/docs/PLAYING.md
nexplay is GPL v3 (LICENSE): its source is at the address at the top. The other programs and libraries here, their licences
and where to get their source: THIRD-PARTY.md.
"""
RUNW = """  nexplay.exe                asks for a game (or shows a menu of those in a folder called games beside it)
  Drop a .nex on nexplay.exe, or: nexplay.exe game.nex, nexplay.exe folder

Windows may say it doesn't know the program: More info, Run anyway. If something goes wrong, nexplay-log.txt here says what."""
RUNL = """  ./nexplay --window game.nex     a game in a window (without --window: the full screen)
  ./nexplay folder                a menu of the .nex files in a folder and the folders in it"""
PIQ = """Games that use the Next's Raspberry Pi work: their Pi program runs in a small ARM computer (pi-qemu, by qemu), with no
way to this PC's files or network."""
PIX = """Games that use the Next's Raspberry Pi need this PC's own qemu (Debian: qemu-user and libc6-armhf-cross), and then have
no SPI link: the 64-bit package has it all in it."""
PIA = "Games that use the Next's Raspberry Pi: their Pi program runs on this board itself."
SDLB = f"It uses the system's SDL2 if there is one, otherwise the one here ({SDL}, zlib licence: SDL2-LICENSE.txt)."

# ---- the packages ----
now = int(time.time())
def write(name, files):
    out = "build/nexplay-" + name
    if name.endswith(".zip"):
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for n, (b, x) in files.items(): z.writestr("nexplay/" + n, b)
    else:
        with tarfile.open(out, "w:gz", compresslevel=9) as t:
            for n, (b, x) in files.items():
                i = tarfile.TarInfo("nexplay/" + n); i.size, i.mode, i.mtime, i.uname, i.gname = len(b), 0o755 if x else 0o644, now, "root", "root"
                t.addfile(i, io.BytesIO(b))
    print(f"{out}  {os.path.getsize(out) / 1e6:.1f} MB, {len(files)} files")
text = lambda s, win: (s.replace("\n", "\r\n") if win else s).encode()

libc, (host, used) = debian(), alpine()
third = open("THIRD-PARTY.md", encoding="utf-8").read()
for n, v, *x in json.load(open(os.path.join(parts, "alpine/list.json"))):
    if f"{n}-{v}.apk" in used and not (f"| {n} {v} |" in third and x[2] in third): sys.exit(f"THIRD-PARTY.md doesn't have {n} {v}")
for v in (os.path.basename(one("debian/libc6_*_armhf.deb")).split("_")[1], SDL):
    if v not in third: sys.exit("THIRD-PARTY.md doesn't have " + v)
def piqemu(win):
    q = "pi-qemu/"
    f = {q + n: (rd("build/pi-qemu/" + n), n == "nextpi-arm") for n in ("vmlinuz-lts", "nextpi-arm", "COPYING", "COPYING.LIB")}
    f.update({q + "lib/" + n: (b, n != "copyright") for n, b in libc.items()})
    if win: f.update({q + os.path.basename(p): (rd(p), 0) for p in glob.glob("build/pi-qemu/*.exe") + glob.glob("build/pi-qemu/*.dll")})
    else:
        f.update({q + "host/" + n: (b, 1) for n, b in host.items()}); f[q + "qemu-system-arm"] = (WRAP, 1)
    return f

lic, sdllic = rd("LICENSE"), rd("build/sdl2/LICENSE.txt")
z = zipfile.ZipFile(one("sdl2/SDL2-*-win32-x64.zip"))
write("windows-x86_64.zip", {
    "nexplay.exe": (rd("build/nexplay.exe"), 1), "SDL2.dll": (z.read("SDL2.dll"), 0), "LICENSE": (lic, 0), "THIRD-PARTY.md": (text(third, True), 0), "SDL2-LICENSE.txt": (sdllic, 0),
    "README.txt": (text(README.format(os="Windows (64-bit)", run=RUNW, f2=" F2 picks another game.", pi=PIQ, sdl=f"SDL2.dll is {SDL} (zlib licence: SDL2-LICENSE.txt)."), True), 0),
    **piqemu(True)})
for name, d, pi in (("x86_64", "x86_64", PIQ), ("x86", "x86", PIX), ("arm64", "arm64", PIA), ("armhf", "arm", PIA)):
    so = f"build/sdl2/{d}/libSDL2-2.0.so.0"; has = os.path.exists(so)
    f = {"nexplay": (rd(f"build/{d}/nexplay"), 1), "LICENSE": (lic, 0), "THIRD-PARTY.md": (text(third, False), 0),
         "README.txt": (text(README.format(os=f"Linux ({name})", run=RUNL, f2="", pi=pi, sdl=SDLB if has else "It needs the system's 32-bit SDL2 (Debian: libsdl2-2.0-0)."), False), 0)}
    if has: f["libSDL2-2.0.so.0"] = (rd(so), 0); f["SDL2-LICENSE.txt"] = (sdllic, 0)
    if name == "x86_64": f.update(piqemu(False))
    write(f"linux-{name}.tar.gz", f)
