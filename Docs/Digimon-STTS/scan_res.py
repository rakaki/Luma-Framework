# -*- coding: utf-8 -*-
import renderdoc as rd
import os, struct, re

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
PATH = r"C:\Users\da7\AppData\Local\Temp\RenderDoc\Digimon Story Time Stranger_2026.10.26_13.37.37_frame2305.rdc"
L = []
def p(s=""):
    L.append(str(s))

def ub(ret):
    if isinstance(ret, (bytes, bytearray, memoryview)):
        return bytes(ret)
    try:
        for x in list(ret):
            if isinstance(x, (bytes, bytearray, memoryview)):
                return bytes(x)
    except Exception:
        pass
    return None

PAT = re.compile(r"(?i)(resol|rate|scale|scal|screen|viewport|size|drs|dynamic)")

cap = rd.OpenCaptureFile()
cap.OpenFile(PATH, "", None)
r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
p("replay %s" % r)

acts = []
def walk(a_):
    for a in a_:
        acts.append(a)
        try:
            walk(a.children)
        except Exception:
            pass
walk(ctl.GetRootActions())
draws = [a for a in acts if (getattr(a, "flags", 0) & rd.ActionFlags.Drawcall)]
p("draws=%d" % len(draws))

seen = {}
sampled = 0
for i, a in enumerate(draws):
    small = int(getattr(a, "numIndices", 999)) <= 8
    if not small and (i % 5):
        continue
    e = int(a.eventId)
    ctl.SetFrameEvent(e, True)
    try:
        st = ctl.GetPipelineState()
    except Exception:
        continue
    sampled += 1
    for sname, stage in (("VS", rd.ShaderStage.Vertex), ("PS", rd.ShaderStage.Pixel)):
        try:
            refl = st.GetShaderReflection(stage)
            if refl is None:
                continue
            sh = int(st.GetShader(stage))
        except Exception:
            continue
        try:
            for cb in refl.constantBlocks:
                cbname = str(getattr(cb, "name", "?"))
                for v in getattr(cb, "variables", []):
                    vn = str(getattr(v, "name", "?"))
                    if PAT.search(vn):
                        key = (sh, vn)
                        if key not in seen:
                            seen[key] = (cbname, getattr(v, "byteOffset", "?"), sname, e)
        except Exception:
            pass

p("sampled events=%d  distinct matched vars=%d" % (sampled, len(seen)))
p("")
p("=== VARIABLES MATCHING resol/rate/scale/screen/size ===")
for (sh, vn), (cbname, off, sname, e) in sorted(seen.items(), key=lambda kv: kv[0][1]):
    p("  %-42s cb=%-12s off=%-5s %s  shader=%d ev=%d" % (vn, cbname, off, sname, sh, e))

# dump TAA $Params
p("")
p("=== TAA $Params @ 74777 ===")
ctl.SetFrameEvent(74777, True)
st = ctl.GetPipelineState()
refl = st.GetShaderReflection(rd.ShaderStage.Pixel)
names = []
try:
    for cb in refl.constantBlocks:
        for v in getattr(cb, "variables", []):
            names.append((int(getattr(v, "byteOffset", 0)), str(getattr(v, "name", "?"))))
except Exception as ex:
    p("refl ERR %r" % (ex,))
names.sort()
blocks = st.GetConstantBlocks(rd.ShaderStage.Pixel)
p("PS cbuffer blocks: %d" % len(blocks))
for bi, b in enumerate(blocks):
    d = getattr(b, "descriptor", None)
    rr = getattr(d, "resource", None) if d is not None else None
    data = ub(ctl.GetBufferData(rr, 0, 432))
    if not data or len(data) < 432:
        p("  cbuf%d: read fail" % bi)
        continue
    fl = list(struct.unpack_from("<108f", data, 0))
    p("  cbuf%d first16: %s" % (bi, ", ".join("%.5g" % v for v in fl[:16])))
    for off, nm in names:
        if off + 4 <= 432:
            idx = off // 4
            vals = fl[idx:idx + 4]
            if any(v != 0 for v in vals):
                p("     %-28s [%3d] %s" % (nm, off, ", ".join("%.6g" % v for v in vals)))

with open(os.path.join(OUT, "scan_res_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE scan_res_report.txt lines=%d" % len(L))
