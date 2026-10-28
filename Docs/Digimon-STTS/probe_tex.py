# -*- coding: utf-8 -*-
# RenderDoc frame probe - dumps texture table + draw/dispatch list
import renderdoc as rd
import os, traceback

ctx = pyrenderdoc
OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
try:
    os.makedirs(OUT, exist_ok=True)
except Exception:
    pass

lines = []
def L(s=""):
    lines.append(str(s))

def safe(label, fn, default=None):
    try:
        return fn()
    except Exception as e:
        L("[ERR] %s: %r" % (label, e))
        return default

L("=== RenderDoc frame probe ===")
api = safe("api", lambda: str(ctx.GetAPIProperties().pipelineType))
L("pipeline: %s" % api)

texs = safe("GetTextures", lambda: ctx.GetTextures(), []) or []
L("texture_count: %d" % len(texs))

rows = []
for t in texs:
    try:
        rid = t.resourceId
        try:
            fmt = t.format.Name()
        except Exception:
            fmt = "?"
        try:
            cc = t.format.compCount
            ct = str(t.format.compType)
        except Exception:
            cc, ct = -1, "?"
        try:
            nm = ctx.GetResourceDescription(rid).name
        except Exception:
            nm = ""
        rows.append(dict(id=int(rid), w=t.width, h=t.height, d=t.depth,
                         mips=t.mips, arr=t.arraySize, samples=t.sampleCount,
                         fmt=fmt, cc=cc, ct=ct, name=nm))
    except Exception as e:
        L("[ERR] tex: %r" % (e,))

L("")
L("=== ALL TEXTURES (id, wxh, mips, arr, samples, format, name) ===")
for r in sorted(rows, key=lambda x: (x["w"] * x["h"]), reverse=True):
    L("%6d  %5dx%-5d m%d a%d s%d  %-24s %s" % (r["id"], r["w"], r["h"], r["mips"], r["arr"], r["samples"], r["fmt"], r["name"]))

# candidate velocity/motion buffers: 2-channel float, or 4ch float at large size
L("")
L("=== CANDIDATES: float/int 2ch or 4ch, size >= 640x360 ===")
cands = []
for r in rows:
    if r["w"] < 640 or r["h"] < 360:
        continue
    f = r["fmt"].upper()
    is_float = ("FLOAT" in f) or ("R11G11B10" in f) or ("R10G10B10" in f)
    if not is_float:
        continue
    if r["cc"] in (2, 4) or "R11G11B10" in f or "R16G16" in f:
        cands.append(r)
        L("%6d  %5dx%-5d %-24s %s" % (r["id"], r["w"], r["h"], r["fmt"], r["name"]))
if not cands:
    L("(none)")

# draw/dispatch timeline
L("")
L("=== DRAWS / DISPATCHES ===")
def walk(acts, depth=0):
    for a in acts:
        try:
            fl = a.flags
            kind = ""
            if fl & rd.ActionFlags.Drawcall:
                kind = "DRAW"
            elif fl & rd.ActionFlags.Dispatch:
                kind = "DISPATCH"
            elif fl & rd.ActionFlags.Clear:
                kind = "CLEAR"
            if kind:
                L("%6d  %-8s %-40s idx=%d disp=%s" % (
                    a.eventId, kind, (a.customName or "")[:40], a.numIndices,
                    str(getattr(a, "dispatchDimension", ""))))
        except Exception as e:
            L("[ERR] act: %r" % (e,))
        try:
            walk(a.children, depth + 1)
        except Exception:
            pass

roots = safe("GetRootActions", lambda: ctx.GetRootActions(), []) or []
walk(roots)

txt = "\n".join(lines)
path = os.path.join(OUT, "probe_report.txt")
try:
    with open(path, "w", encoding="utf-8") as f:
        f.write(txt)
    print("WROTE:", path)
    print("lines:", len(lines), "textures:", len(texs), "candidates:", len(cands))
except Exception as e:
    print("WRITE FAILED:", e)
    print(txt[:3000])
