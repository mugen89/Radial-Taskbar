"""Layers on the wheel, on the hidden desktop: the wheel shows one layer at a time, scrolling and Q/E stay on it, a click
of the mouse wheel on the centre (or R) moves to the next layer, and the anchors decide where the wheel opens.
The pins point at a file that does not exist, so even a click that landed on one would start nothing.

python -X utf8 layers.py [path to RadialTaskbar.exe]"""
import ctypes as C, ctypes.wintypes as W, json, os, shutil, sys, time
import hid
hid.enter()
import live_util as L
S, u = L.S, L.u
EXE = os.path.join(S, "ly_h.exe")
shutil.copy(sys.argv[1] if len(sys.argv) > 1 else L.EXE, EXE)
HID, CLS = "RadialTaskbarHidden.alt", "RadialTaskbarOverlay.alt"
GONE = "C:\\rt_live_nothing_here\\none.exe"
bad = []


def check(n, ok, more=""):
    print(("ok   " if ok else "FAIL ") + n, more, flush=True)
    if not ok: bad.append(n)


def until(f, sec=6):
    t = time.time()
    while time.time() - t < sec:
        if f(): return True
        time.sleep(0.1)
    return False


D = os.path.join(S, "data40h")


def cfg():
    try: return json.load(open(os.path.join(D, "config.json"), encoding="utf-8"))
    except Exception: return {}


# Work: A, B, E.  Play: C, D, F (locked).
PROFILES = [("a", "A", "work", False), ("b", "B", "work", False), ("c", "C", "play", False), ("d", "D", "play", False), ("e", "E", "work", False), ("f", "F", "play", True)]


def start(active=0, anchor_layer=False, start_layer="", anchor_profile=False, anchors=None):
    shutil.rmtree(D, ignore_errors=True); os.makedirs(D)
    pin = lambda p, i: {"id": "%s%d" % (p, i), "kind": "file", "name": "%s%d" % (p.upper(), i), "target": GONE}
    anchors = anchors or {}
    c = {"version": 2, "firstRun": False, "hotkey": {"mods": 14, "vk": 123}, "skin": "", "activeProfile": active,
         "behavior": {"trayIcon": False, "taskbarMenu": False, "anchorLayer": anchor_layer, "startLayer": start_layer, "anchorProfile": anchor_profile},
         "layout": {"type": "radial", "anchor": "center"},
         "layers": [{"id": "work", "name": "Work", "anchor": anchors.get("work", "")}, {"id": "play", "name": "Play", "anchor": anchors.get("play", "")}],
         "profiles": [{"id": p, "name": n, "layer": l, "locked": k, "pins": [pin(p, i) for i in range(5)]} for p, n, l, k in PROFILES]}
    json.dump(c, open(os.path.join(D, "config.json"), "w"))
    p = hid.Proc([EXE, "--background"], dict(os.environ, RADIALTASKBAR_DATA=D, RADIALTASKBAR_LOG=os.path.join(D, "log.txt"), RadialTaskbar_SKINS=L.SKINS))
    until(lambda: u.FindWindowW(HID, None), 10)
    time.sleep(0.8)
    return p


def overlay(): return u.FindWindowW(CLS, None)


def opened():
    L.command("open\n", HID)
    return until(lambda: (lambda h: bool(h and u.IsWindowVisible(h)))(overlay()), 4)


def closed():
    u.PostMessageW(overlay(), 0x100, 0x1B, 0)
    return until(lambda: not u.IsWindowVisible(overlay()), 4)


def wheel(notches):
    d = (120 * notches) & 0xFFFF
    u.PostMessageW(overlay(), 0x20A, d << 16, (400 << 16) | 400)
    time.sleep(0.9)


def key(k):
    u.PostMessageW(overlay(), 0x100, ord(k), 0)
    time.sleep(0.9)


def middle_click_centre():
    h = overlay()
    r = W.RECT(); u.GetClientRect(h, C.byref(r))
    lp = ((r.bottom // 2) << 16) | (r.right // 2)  # a centred wheel's hub
    u.PostMessageW(h, 0x200, 0, lp); time.sleep(0.1)
    u.PostMessageW(h, 0x207, 0x10, lp); time.sleep(0.08)
    u.PostMessageW(h, 0x208, 0, lp)
    time.sleep(0.9)


def active(want):
    return until(lambda: cfg().get("activeProfile") == want, 6)


def now(): return str(cfg().get("activeProfile"))


def last_of(layer):
    for l in cfg().get("layers", []):
        if l.get("id") == layer: return l.get("last", "")
    return None


def quit_(p):
    L.command("quit\n", HID)
    return p.wait(8) == 0


# 1. no anchors: the wheel opens where it was left, and moves within a layer
p = start(0)
check("the wheel opens", opened())
check("  on A", active(0), now())
wheel(-1)
check("scrolling stays on the layer: A to B, not C", active(1), now())
wheel(-1)
check("  B to E", active(4), now())
wheel(-1)
check("  and round to A", active(0), now())
L.capture(overlay(), os.path.join(S, "layer_work.png"))
key("R")
check("R: the next layer, on its first profile (C)", active(2), now())
log = open(os.path.join(D, "log.txt"), errors="replace").read()
check("  the overlay says which layer", "overlay: layer 2 of 2" in log)
time.sleep(0.6)
L.capture(overlay(), os.path.join(S, "layer_play.png"))
wheel(-1)
check("on Play: C to D", active(3), now())
wheel(-1)
check("  the locked F is passed by: D to C", active(2), now())
key("E")
check("E stays on the layer too: C to D", active(3), now())
middle_click_centre()
check("a click of the mouse wheel on the centre: back to Work, where it was left (A)", active(0), now())
middle_click_centre()
check("  and to Play, where it was left (D)", active(3), now())
check("the wheel stays open", u.IsWindowVisible(overlay()))
# (Away from the centre a radial wheel aims at the item in that direction, and a click of the mouse wheel there opens a
# new window of it, as before: not tried here, so nothing is ever started.)
check("closes", closed())
check("each layer remembers where it was left", last_of("work") == "a" and last_of("play") == "d", "%s %s" % (last_of("work"), last_of("play")))
check("opens again", opened())
check("  where it was left, on Play (D)", active(3), now())
closed()
check("program ends", quit_(p))

# 2. the profile anchored: each layer starts on its anchor, or its first profile
p = start(1, anchor_profile=True, anchors={"play": "d"})
check("anchored profile: opens", opened())
check("  on Work's first profile, A, though B was in use", active(0), now())
key("R")
check("  Play starts on its anchor, D", active(3), now())
wheel(-1)
check("  moving on to C", active(2), now())
closed()
opened()
check("  opening again: back on Play's anchor, D", active(3), now())
closed()
check("program ends", quit_(p))

# 3. both anchored: always the same place
p = start(0, anchor_layer=True, start_layer="play", anchor_profile=True, anchors={"play": "d"})
check("both anchored: opens", opened())
check("  on Play's anchor, D, though A was in use", active(3), now())
key("R")
wheel(-1)
check("  moving to Work and on to B", active(1), now())
closed()
opened()
check("  opening again: D, the same place", active(3), now())
closed()
check("program ends", quit_(p))

# 4. anchors that went away: the first layer, its first profile
p = start(3, anchor_layer=True, start_layer="gone", anchor_profile=True, anchors={"work": "zz", "play": "zz"})
check("deleted anchors: opens", opened())
check("  on the first layer's first profile, A", active(0), now())
closed()
c = cfg()
check("  the anchors that went away are forgotten", c.get("behavior", {}).get("startLayer", "") == "" and all(l.get("anchor", "") == "" for l in c.get("layers", [])),
      json.dumps({"start": c.get("behavior", {}).get("startLayer"), "layers": c.get("layers")}))
check("program ends", quit_(p))

print("pictures in", S)
print("PASSED" if not bad else "FAILED: " + ", ".join(bad))
sys.exit(1 if bad else 0)
