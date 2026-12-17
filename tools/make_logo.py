#!/usr/bin/env python3
"""Writes assets/tl_logo_ink.svg into the panel script as plain polygons (between the LOGO marks):
no image to load, so it survives freezing and stays sharp at any size. Holes run the other way
round from their outlines, so the default fill rule leaves them open."""
import re
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent.parent
NS = "{http://www.w3.org/2000/svg}"
root = ET.parse(ROOT / "assets" / "tl_logo_ink.svg").getroot()
vx, vy, vw, vh = map(float, root.get("viewBox").split())


def flatten(d):
    toks = re.findall(r"[A-Za-z]|-?\d*\.?\d+", d)
    i, cmd, x, y, polys, cur = 0, "", 0.0, 0.0, [], []
    def num():
        nonlocal i
        i += 1
        return float(toks[i - 1])
    while i < len(toks):
        if toks[i].isalpha():
            cmd = toks[i]
            i += 1
        if cmd == "Z":
            polys.append((cur, True)); cur = []
            continue
        if cmd == "M":
            if cur: polys.append((cur, False))
            x, y = num(), num(); cur = [(x, y)]; cmd = "L"
        elif cmd == "L": x, y = num(), num(); cur.append((x, y))
        elif cmd == "H": x = num(); cur.append((x, y))
        elif cmd == "V": y = num(); cur.append((x, y))
        elif cmd == "C":
            p = [(x, y)] + [(num(), num()) for _ in range(3)]
            for k in range(1, 7):
                t, u = k / 6, 1 - k / 6
                cur.append(tuple(u**3 * p[0][a] + 3 * u * u * t * p[1][a] + 3 * u * t * t * p[2][a] + t**3 * p[3][a] for a in (0, 1)))
            x, y = p[3]
        else:
            raise SystemExit(f"path command {cmd} not handled")
    if cur: polys.append((cur, False))
    return polys


def area(p): return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(p, p[1:] + p[:1])) / 2
def inside(q, p):
    c = False
    for (x0, y0), (x1, y1) in zip(p, p[1:] + p[:1]):
        if (y0 > q[1]) != (y1 > q[1]) and q[0] < (x1 - x0) * (q[1] - y0) / (y1 - y0) + x0: c = not c
    return c


fills, strokes = [], []
def walk(e, ops):
    t = e.get("transform")
    if t: ops = ops + [(n, [float(v) for v in re.split(r"[ ,]+", a.strip())]) for n, a in re.findall(r"(\w+)\(([^)]*)\)", t)]
    if e.tag == NS + "path":
        polys = []
        for pts, closed in flatten(e.get("d")):
            for n, a in reversed(ops):
                if n == "scale": pts = [(x * a[0], y * (a[1] if len(a) > 1 else a[0])) for x, y in pts]
                elif n == "translate": pts = [(x + a[0], y + (a[1] if len(a) > 1 else 0)) for x, y in pts]
                else: raise SystemExit(n)
            polys.append([((x - vx) / vh, (y - vy) / vh) for x, y in pts])
        if e.get("fill") == "none": strokes.append((float(e.get("stroke-width")) / vh, polys))
        else:
            group = []
            for k, p in enumerate(polys):
                hole = sum(inside(p[0], q) for j, q in enumerate(polys) if j != k) % 2
                group.append(p[::-1] if (area(p) > 0) == bool(hole) else p)
            fills.append(group)
    elif e.tag not in (NS + "svg", NS + "g"): raise SystemExit(f"{e.tag} not handled")
    for c in e: walk(c, ops)
walk(root, [])

fmt = lambda ps: "[" + ",".join("[" + ",".join(f"{v:.4f}".rstrip("0").rstrip(".") for q in p for v in q) + "]" for p in ps) + "]"
js = (f"var LOGO_W = {vw / vh:.4f}; // times its height\nvar LOGO_FILL = [\n\t" + ",\n\t".join(fmt(g) for g in fills)
      + "\n];\nvar LOGO_LINE = [" + ", ".join(f"[{w:.4f}, {fmt(p)}]" for w, p in strokes) + "];\n")
f = ROOT / "device" / "quadrant2_panel.js"
s = f.read_text()
a, b = s.index("// LOGO {\n") + len("// LOGO {\n"), s.index("// } LOGO")
f.write_text(s[:a] + js + s[b:])
print(f"logo: {len(fills)} shapes, {len(js)} characters")
