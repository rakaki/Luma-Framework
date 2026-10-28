import renderdoc as rd
ctx = pyrenderdoc
ctx.SetEventID([], 71451, 0)
try:
    a = ctx.CurAction()
    print("current event =", a.eventId)
except Exception as e:
    print("set done:", e)
