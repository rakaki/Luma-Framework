# -*- coding: utf-8 -*-
import renderdoc as rd
import os, glob, struct

OUT = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/_sr_research"
T = r"C:\Users\da7\AppData\Local\Temp\RenderDoc"
L = []
def p(s=""):
    L.append(str(s))

files = sorted(glob.glob(os.path.join(T, "*.rdc")), key=os.path.getmtime)
cap = rd.OpenCaptureFile()
cap.OpenFile(files[-1], "", None)
r, ctl = cap.OpenCapture(rd.ReplayOptions(), None)
p("file %s replay %s" % (os.path.basename(files[-1]), r))
ctl.SetFrameEvent(71451, True)

bufs = {}
for b in ctl.GetBuffers():
    try:
        bufs[int(b.resourceId)] = int(b.length)
    except Exception:
        pass
p("buffers=%d" % len(bufs))
big = sorted(bufs.items(), key=lambda kv: -kv[1])[:6]
p("largest: %s" % (big,))

def read(res, n):
    ret = ctl.GetBufferData(rd.ResourceId(res) if not hasattr(res, "id") else res, 0, n)
    if isinstance(ret, (bytes, bytearray, memoryview)):
        return bytes(ret)
    for x in list(ret):
        if isinstance(x, (bytes, bytearray, memoryview)):
            return bytes(x)
    return None

st = ctl.GetPipelineState()
for b in st.GetConstantBlocks(rd.ShaderStage.Pixel):
    d = getattr(b, "descriptor", None)
    res = getattr(d, "resource", None) if d is not None else None
    rid_ = 0
    try:
        rid_ = int(res)
    except Exception:
        pass
    p("")
    p("bound cbuffer res=%d size=%s" % (rid_, bufs.get(rid_, "?")))
    data = read(res, bufs.get(rid_, 65536))
    if not data:
        p("  read fail")
        continue
    n = len(data) // 4
    fl = struct.unpack_from("<%df" % n, data, 0)
    p("  floats=%d" % n)
    hits = []
    for i in range(0, n - 28, 4):
        if abs(fl[i] - 1.0) < 1e-6 and abs(fl[i+1] - 1.0) < 1e-6 and abs(fl[i+2]) < 1e-6 and abs(fl[i+3]) < 1e-6:
            v4, v5, v6 = fl[i+4], fl[i+5], fl[i+6]
            if abs(v4) + abs(v5) + abs(v6) > 0.5:
                hits.append(i * 4)
    p("  candidate $Params offsets (bytes): %s" % (hits[:10],))
    if hits:
        off = hits[0]
        start = off // 4
        names = ["DiffuseColor","wCameraPosition","wCameraRightVector","wCameraUpVector",
                 "wCameraFrontVector","wCameraProjJitter","ColorTextureSize",
                 "TemporalAAParams0","TemporalAAParams1","TemporalAAParams2","TemporalAAParams3",
                 "TemporalAAParams4","TemporalAAParams5","TemporalAAParams6",
                 "CorrectHistoryViewParams"]
        p("  --- decoded at +%d ---" % off)
        for k, nm in enumerate(names):
            base = start + k * 4
            if base + 4 <= n:
                p("   %-24s %s" % (nm, ", ".join("%+11.5g" % fl[base + j] for j in range(4))))
        for k, nm in [(15, "PrevViewProj"), (19, "DepthViewProj"), (23, "ViewProj")]:
            base = start + k * 4
            p("   %s:" % nm)
            for row in range(4):
                b2 = base + row * 4
                if b2 + 4 <= n:
                    p("     %s" % ", ".join("%+11.5g" % fl[b2 + j] for j in range(4)))

with open(os.path.join(OUT, "cbscan_report.txt"), "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE cbscan_report.txt")
