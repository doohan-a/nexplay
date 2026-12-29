# get-pi-parts: what the Windows and Linux packages need from others, each checked against its publisher's own checksum.
#   python -I tools/get-pi-parts.py <folder>
#     <folder>/sdl2     SDL2.dll's zip, from SDL's releases on GitHub
#     <folder>/debian   the C library for 32-bit ARM (libc6, armhf), for Pi programs that aren't static builds
#     <folder>/alpine   qemu-system-arm for x86-64 Linux and the libraries it needs, with its list (list.json: licences, homes, recipes)
# qemu for Windows and the ARM computer's Linux are fetched by hand: docs/DEVELOPING.md.
import base64, glob, hashlib, io, json, lzma, os, re, sys, tarfile, zlib
import urllib.request as U
from concurrent.futures import ThreadPoolExecutor

SDL = "2.32.10"
ALPINE = "https://dl-cdn.alpinelinux.org/alpine/latest-stable"
DEBIAN = "https://deb.debian.org/debian"

def get(u): return U.urlopen(U.Request(u, headers={"User-Agent": "curl/8"}), timeout=60).read()
def save(d, name, b):
    os.makedirs(os.path.join(sys.argv[1], d), exist_ok=True)
    open(os.path.join(sys.argv[1], d, name), "wb").write(b); print(d + "/" + name, len(b))
def need(ok, what):
    if not ok: sys.exit(what + ": its checksum is wrong")

for d in ("sdl2", "debian", "alpine"):
    if glob.glob(os.path.join(sys.argv[1], d, "*")): sys.exit(sys.argv[1] + " already has parts in it: start with an empty folder")

name = f"SDL2-{SDL}-win32-x64.zip"
a = next(x for x in json.loads(get(f"https://api.github.com/repos/libsdl-org/SDL/releases/tags/release-{SDL}"))["assets"] if x["name"] == name)
b = get(a["browser_download_url"]); need(a["digest"] == "sha256:" + hashlib.sha256(b).hexdigest(), name); save("sdl2", name, b)

found = []                                                                  # (the newest of the release's and its updates')
for base, dist in ((DEBIAN, "stable"), (DEBIAN, "stable-updates"), ("https://security.debian.org/debian-security", "stable-security")):
    for x in lzma.decompress(get(f"{base}/dists/{dist}/main/binary-armhf/Packages.xz")).decode().split("\n\n"):
        if x.startswith("Package: libc6\n"):
            e = dict(l.split(": ", 1) for l in x.split("\n") if re.match(r"[\w-]+: ", l)); found.append(([int(n) for n in re.findall(r"\d+", e["Version"])], base, e))
_, base, e = max(found, key=lambda x: x[0])
b = get(base + "/" + e["Filename"].replace("+", "%2B")); need(e["SHA256"] == hashlib.sha256(b).hexdigest(), "libc6"); save("debian", os.path.basename(e["Filename"]), b)

P, prov = {}, {}
bare = lambda x: re.split("[=<>~]", x)[0]
for repo in ("main", "community"):
    t = tarfile.open(fileobj=io.BytesIO(get(f"{ALPINE}/{repo}/x86_64/APKINDEX.tar.gz")), mode="r:gz").extractfile("APKINDEX").read().decode()
    for x in t.split("\n\n"):
        d = {l[0]: l[2:] for l in x.split("\n") if len(l) > 1}
        if not d: continue
        d["repo"] = repo; P[d["P"]] = d; prov[d["P"]] = d["P"]
        for y in d.get("p", "").split(): prov.setdefault(bare(y), d["P"])
todo, want = ["qemu-system-arm"], set()
while todo:
    n = todo.pop()
    if n in want: continue
    want.add(n); todo += [prov[bare(x)] for x in P[n].get("D", "").split() if x[0] != "!" and bare(x) in prov]
def apk(n):
    f = f"{n}-{P[n]['V']}.apk"; b = get(f"{ALPINE}/{P[n]['repo']}/x86_64/{f}")
    z = zlib.decompressobj(31); z.decompress(b); rest = z.unused_data                      # (the index has the SHA-1 of its second gzip member)
    z = zlib.decompressobj(31); z.decompress(rest); c = rest[:len(rest) - len(z.unused_data)]
    need(P[n]["C"] == "Q1" + base64.b64encode(hashlib.sha1(c).digest()).decode(), f); return f, b
for f, b in ThreadPoolExecutor(8).map(apk, sorted(want)): save("alpine", f, b)
save("alpine", "list.json", json.dumps([[n, P[n]["V"], P[n].get("L"), P[n].get("U"), f"{P[n]['c']}/{P[n]['repo']}/{P[n].get('o', n)}"] for n in sorted(want)]).encode())
