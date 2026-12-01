"""Containers on the real wheel, on the hidden desktop: the wheel asks a stand-in Docker engine what runs when it opens,
and a click on a container stops or starts it there. The person's own Docker is never asked, and nothing is opened in a
browser (so no repository is clicked here).

python -X utf8 connectors.py [path to RadialTaskbar.exe]"""
import json, os, shutil, sys, time
import hid
hid.enter()
import live_util as L
from fake_docker import FakeDocker, WEB, DB
S, u = L.S, L.u
EXE = os.path.join(S, "conn_h.exe")
shutil.copy(sys.argv[1] if len(sys.argv) > 1 else L.EXE, EXE)
bad = []


def check(n, ok, more=""):
    print(("ok   " if ok else "FAIL ") + n, more, flush=True)
    if not ok: bad.append(n)


def until(f, sec=8):
    t = time.time()
    while time.time() - t < sec:
        if f(): return True
        time.sleep(0.05)
    return False


docker = FakeDocker()
time.sleep(0.3)
D = os.path.join(S, "data31h")
shutil.rmtree(D, ignore_errors=True); os.makedirs(D)
w = os.environ["WINDIR"]
conf = {"version": 2, "firstRun": False, "profileSkins": True, "hotkey": {"mods": 14, "vk": 123},
        "behavior": {"trayIcon": False, "taskbarMenu": False, "warpCursor": False},
        "connectors": {"v": 2, "docker": {"on": True, "click": "toggle", "launch": False, "marks": True, "tell": True, "host": docker.host},
                       "github": {"on": True, "opens": "releases"}},
        "activeProfile": 0,
        "profiles": [{"id": "m", "name": "Main", "pins": [
            {"id": "d1", "kind": "service", "service": "docker", "name": "web", "target": "stack-web-1"},
            {"id": "d2", "kind": "service", "service": "docker", "name": "stack", "target": "compose:stack", "action": "start"},
            {"id": "r1", "kind": "service", "service": "github", "name": "Hello-World", "target": "octocat/Hello-World"},
            {"id": "x", "kind": "file", "name": "Explorer", "target": w + "\\explorer.exe"}]},
            {"id": "o", "name": "Other", "pins": [{"id": "y", "kind": "file", "name": "Notepad", "target": w + "\\System32\\notepad.exe"}]}]}
json.dump(conf, open(os.path.join(D, "config.json"), "w"))
LOG = os.path.join(D, "log.txt")
env = dict(os.environ, RADIALTASKBAR_DATA=D, RADIALTASKBAR_LOG=LOG, RadialTaskbar_SKINS=L.SKINS)
p = hid.Proc([EXE, "--background"], env)
check("resident starts", until(lambda: u.FindWindowW("RadialTaskbarHidden.alt", None), 20))


def log():
    try: return open(LOG, encoding="utf-8", errors="replace").read()
    except OSError: return ""


def overlay(): return u.FindWindowW("RadialTaskbarOverlay.alt", None)


def key(vk):
    h = overlay()
    u.PostMessageW(h, 0x100, vk, 1); time.sleep(0.05)
    u.PostMessageW(h, 0x101, vk, 0xC0000001)


# 1. opening asks Docker what runs, without waiting for it
docker.forget()
L.command("open")
check("the wheel opens", until(lambda: u.IsWindowVisible(overlay()), 10))
check("it asks Docker what runs", until(lambda: docker.asked("GET /containers/json?all=1 "), 5))
check("and hears the answer", until(lambda: "overlay: docker answers, 2 containers, 1 running" in log(), 5))

# 2. a click on the running container stops it
docker.forget()
key(ord("1"))
check("a click on a running container stops it", until(lambda: docker.asked("POST /containers/%s/stop?t=10 " % WEB), 8))
check("  and only that one", until(lambda: not docker.running[WEB], 3) and not docker.asked("POST /containers/%s" % DB))
check("  the wheel closes", until(lambda: not u.IsWindowVisible(overlay()), 5))

# 3. next time it shows as stopped, and a click on the project starts both, the database first
time.sleep(0.6)
docker.forget()
L.command("open")
check("asked again", until(lambda: "overlay: docker answers, 2 containers, 0 running" in log(), 6))
key(ord("2"))
check("the project starts", until(lambda: all(docker.running.values()), 8))
order = docker.posts()
check("  the database before the web server", len(order) == 2 and DB in order[0] and WEB in order[1], str(order))

# 4. many openings: one question each, nothing left behind
until(lambda: not u.IsWindowVisible(overlay()), 5)
time.sleep(1.0)
before = L.stats(p.pid)
docker.forget()
for i in range(30):
    L.command("open")
    until(lambda: u.IsWindowVisible(overlay()), 5)
    time.sleep(0.25)
    key(0x1B)
    until(lambda: not u.IsWindowVisible(overlay()), 5)
    time.sleep(0.1)
time.sleep(1.5)
after = L.stats(p.pid)
gets = sum(1 for q in docker.seen if q.startswith("GET"))
check("30 openings ask Docker about 30 times", 25 <= gets <= 30, str(gets))
check("  and leave no handles behind", after[0] - before[0] < 25, "handles %d -> %d, private %.1f -> %.1f MB" % (before[0], after[0], before[1], after[1]))

# 5. switched off: Docker is not asked when the wheel opens
until(lambda: not u.IsWindowVisible(overlay()), 5)
conf["connectors"]["docker"]["on"] = False
json.dump(conf, open(os.path.join(D, "config.json"), "w"))
L.command("reload")
time.sleep(0.8)
docker.forget()
L.command("open")
time.sleep(1.5)
check("switched off: Docker is never asked", not docker.asked("GET"))
key(0x1B)  # Esc closes it

L.command("quit")
try: p.wait(10)
except TimeoutError:
    p.kill(); bad.append("quit")
docker.stop()
print("\n".join(l for l in log().splitlines() if "docker" in l))
print("PASSED" if not bad else "FAILED: " + ", ".join(bad))
sys.exit(1 if bad else 0)
