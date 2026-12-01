"""The settings window with connectors, on the hidden desktop: the "..." button beside Taskbar, Docker's list (asked of a
stand-in engine, never the person's Docker), adding a Compose project from it, GitHub without an account, and the
Connectors page: its switch and Collapse all.

python -X utf8 connectors_page.py [path to RadialTaskbar.exe]"""
import ctypes as C, ctypes.wintypes as W, json, os, shutil, sys, time
import hid
hid.enter()
import live_util as L
from fake_docker import FakeDocker
S, u = L.S, L.u
EXE = os.path.join(S, "cp_h.exe")
shutil.copy(sys.argv[1] if len(sys.argv) > 1 else L.EXE, EXE)
bad = []


def check(n, ok, more=""):
    print(("ok   " if ok else "FAIL ") + n, more, flush=True)
    if not ok: bad.append(n)


def until(f, sec=8):
    t = time.time()
    while time.time() - t < sec:
        if f(): return True
        time.sleep(0.1)
    return False


docker = FakeDocker("rt_live_docker_page")
D = os.path.join(S, "data32h")
shutil.rmtree(D, ignore_errors=True); os.makedirs(D)
w = os.environ["WINDIR"]
conf = {"version": 2, "firstRun": False, "profileSkins": True, "behavior": {"trayIcon": False, "taskbarMenu": False}, "activeProfile": 0,
        "connectors": {"v": 2, "docker": {"on": True, "launch": False, "host": docker.host}, "github": {"on": True}},
        "profiles": [{"id": "m", "name": "Main", "pins": [{"id": "x", "kind": "file", "name": "Explorer", "target": w + "\\explorer.exe"}]}]}
json.dump(conf, open(os.path.join(D, "config.json"), "w"))


def cfg():
    try: return json.load(open(os.path.join(D, "config.json"), encoding="utf-8"))
    except Exception: return {}


def pins(): return cfg().get("profiles", [{}])[0].get("pins", [])


env = dict(os.environ, RADIALTASKBAR_DATA=D, RADIALTASKBAR_LOG=os.path.join(D, "log.txt"), RadialTaskbar_SKINS=L.SKINS)
s = hid.Proc([EXE, "--settings-window", "--page", "0"], env)
check("settings open", until(lambda: u.FindWindowW("RadialTaskbarSettings.alt", None), 15))
h = u.FindWindowW("RadialTaskbarSettings.alt", None)
u.SetWindowPos.argtypes = [W.HWND, W.HWND, C.c_int, C.c_int, C.c_int, C.c_int, W.UINT]
dpi = u.GetDpiForWindow(h) / 96.0
wr, cr = W.RECT(), W.RECT(); u.GetWindowRect(h, C.byref(wr)); u.GetClientRect(h, C.byref(cr))
u.SetWindowPos(h, None, 30, 30, int(1180 * dpi) + (wr.right - wr.left) - cr.right, int(780 * dpi) + (wr.bottom - wr.top) - cr.bottom, 0x14)
time.sleep(1.0)


def lp(x, y): return (int(y * dpi) << 16) | int(x * dpi)


def click(x, y, wait=0.5):
    u.PostMessageW(h, 0x200, 0, lp(x, y)); time.sleep(0.08)
    u.PostMessageW(h, 0x201, 1, lp(x, y)); time.sleep(0.08)
    u.PostMessageW(h, 0x202, 0, lp(x, y)); time.sleep(wait)


# the add panel at 1180 x 780: the buttons from y 182 to 240, "..." at the right end; its menu rows every 40 from y 254
MORE = (1116, 211)
time.sleep(1.5)
# 1. "..." > Docker containers: the list is asked of Docker
docker.forget()
click(*MORE, wait=0.8)
L.capture(h, os.path.join(S, "conn_menu_live.png"))
click(1000, 313, wait=0.3)
check("Docker's list is asked for", until(lambda: docker.asked("GET /containers/json?all=1 "), 6))
time.sleep(0.8)
L.capture(h, os.path.join(S, "conn_docker_live.png"))
# 2. the first line is the Compose project: a click adds it
click(950, 344, wait=1.0)
check("a click adds the project", until(lambda: any(p.get("kind") == "service" and p.get("target") == "compose:stack" for p in pins())), str([(p.get("name"), p.get("target")) for p in pins()]))
added = [p for p in pins() if p.get("kind") == "service"]
check("  as a Docker pin named after it", len(added) == 1 and added[0].get("service") == "docker" and added[0].get("name") == "stack")
check("  adding asked Docker nothing more", not docker.posts())
click(950, 344, wait=0.8)
check("a second click does not add it twice", len([p for p in pins() if p.get("kind") == "service"]) == 1)
# 3. "..." > GitHub without a user name or token: says what to do
click(*MORE, wait=0.8)
click(1000, 353, wait=1.0)
L.capture(h, os.path.join(S, "conn_github_live.png"))
# 4. the Connectors page: switch Docker off, then fold everything
click(91, 447, wait=1.0)
L.capture(h, os.path.join(S, "conn_page_live.png"))
click(1110, 129, wait=1.0)
check("the switch turns Docker off", until(lambda: cfg().get("connectors", {}).get("docker", {}).get("on") is False))
click(1077, 51, wait=1.0)
L.capture(h, os.path.join(S, "conn_folded_live.png"))
click(1077, 51, wait=1.0)
L.capture(h, os.path.join(S, "conn_unfolded_live.png"))
click(1110, 129, wait=1.0)
check("and on again", until(lambda: cfg().get("connectors", {}).get("docker", {}).get("on") is True))
# 5. every connector off: "..." offers the way to the Connectors page
click(1077, 51, wait=1.0)   # fold all: the cards are 66 apart from Docker's
click(1110, 129, wait=0.8)  # Docker off
click(1110, 195, wait=0.8)  # GitHub off
on = lambda n: cfg().get("connectors", {}).get(n, {}).get("on")
check("both switched off", until(lambda: on("docker") is False and on("github") is False), "%s %s" % (on("docker"), on("github")))
L.capture(h, os.path.join(S, "conn_page_off.png"))
click(68, 111, wait=1.0)    # Pins
click(*MORE, wait=0.8)
L.capture(h, os.path.join(S, "conn_menu_none_live.png"))
click(1000, 321, wait=1.2)  # Turn on connectors, below Installed apps
L.capture(h, os.path.join(S, "conn_page_after.png"))
from PIL import Image, ImageChops
title = lambda f: Image.open(os.path.join(S, f)).convert("RGB").crop((int(240 * dpi), int(20 * dpi), int(700 * dpi), int(80 * dpi)))
check("Turn on connectors leads to the Connectors page", ImageChops.difference(title("conn_page_off.png"), title("conn_page_after.png")).getbbox() is None)
check("  (the Pins page looks different there)", ImageChops.difference(title("conn_page_off.png"), title("conn_menu_none_live.png")).getbbox() is not None)
u.PostMessageW(h, 0x10, 0, 0)
check("settings close", s.wait(8) == 0)
docker.stop()
print("pictures in", S)
print("PASSED" if not bad else "FAILED: " + ", ".join(bad))
sys.exit(1 if bad else 0)
