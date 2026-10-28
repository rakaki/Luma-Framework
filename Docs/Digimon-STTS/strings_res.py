
import re
p = r"d:/SteamLibrary/steamapps/common/Digimon Story Time Stranger/Digimon Story Time Stranger.exe"
d = open(p, "rb").read()
strs = set()
for m in re.findall(rb"[ -~]{4,120}", d):
    strs.add(m.decode("latin1"))
pat = re.compile(r"(?i)(resolution|render_?scale|scale_?rate|dynamic_?res|drs|upscal|super_?res|dlss|fsr)")
hits = sorted(s for s in strs if pat.search(s) and len(s) < 90)
for s in hits[:120]:
    print(s)
print("---- total:", len(hits))
