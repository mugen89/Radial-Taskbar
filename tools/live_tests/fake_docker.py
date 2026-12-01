"""A stand-in Docker engine on a pipe of its own, so live tests never ask (or change) the person's real Docker.
Two containers of the Compose project "stack": a web server that runs and a database that does not."""
import ctypes as C, ctypes.wintypes as W, json, os, threading

k = C.WinDLL("kernel32", use_last_error=True)
k.CreateNamedPipeW.restype = W.HANDLE
k.CreateNamedPipeW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, W.DWORD, W.DWORD, W.DWORD, W.DWORD, C.c_void_p]
k.ConnectNamedPipe.argtypes = [W.HANDLE, C.c_void_p]
k.ReadFile.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.POINTER(W.DWORD), C.c_void_p]
k.WriteFile.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.POINTER(W.DWORD), C.c_void_p]
k.FlushFileBuffers.argtypes = [W.HANDLE]
k.DisconnectNamedPipe.argtypes = [W.HANDLE]
k.CloseHandle.argtypes = [W.HANDLE]
k.CreateFileW.restype = W.HANDLE
k.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p, W.DWORD, W.DWORD, W.HANDLE]

WEB, DB = "1" * 64, "2" * 64


class FakeDocker:
    def __init__(self, name="rt_live_docker"):
        self.pipe = r"\\.\pipe\%s_%d" % (name, os.getpid())
        self.host = "npipe:////./pipe/%s_%d" % (name, os.getpid())  # what the settings file says
        self.running = {WEB: True, DB: False}
        self.seen, self.lock, self.quit = [], threading.Lock(), False
        threading.Thread(target=self._serve, daemon=True).start()

    def listing(self):
        def one(i, name, image, svc, port, made):
            return {"Id": i, "Names": ["/" + name], "Image": image, "State": "running" if self.running[i] else "exited", "Created": made,
                    "Ports": [{"IP": "0.0.0.0", "PrivatePort": port, "PublicPort": port, "Type": "tcp"}],
                    "Labels": {"com.docker.compose.project": "stack", "com.docker.compose.service": svc}}
        # The web server's port is one nothing on a PC listens on: adding it asks that page for a logo.
        return json.dumps([one(WEB, "stack-web-1", "nginx", "web", 49151, 2), one(DB, "stack-db-1", "postgres:16", "db", 5432, 1)])

    def _answer(self, line):
        parts = line.split(" ")
        if len(parts) > 1 and parts[0] == "GET" and parts[1] == "/containers/json?all=1":
            body = self.listing().encode()
            return b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n" % len(body) + body
        if len(parts) > 1 and parts[0] == "POST" and parts[1].startswith("/containers/"):
            cid, verb = parts[1].split("/")[2], parts[1].split("/")[3].split("?")[0]
            if cid in self.running:
                self.running[cid] = verb != "stop"
                return b"HTTP/1.1 204 No Content\r\n\r\n"
        return b"HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\n{}"

    def _serve(self):
        listen = lambda: k.CreateNamedPipeW(self.pipe, 3, 0, 255, 65536, 65536, 0, None)
        nxt = listen()  # like Docker, one end is always waiting
        while not self.quit:
            h = nxt
            ok = k.ConnectNamedPipe(h, None) or C.get_last_error() == 535
            nxt = listen()
            if ok and not self.quit:
                got, buf, n = b"", C.create_string_buffer(4096), W.DWORD()
                while b"\r\n\r\n" not in got and k.ReadFile(h, buf, 4096, C.byref(n), None) and n.value:
                    got += buf.raw[:n.value]
                line = got.split(b"\r\n")[0].decode("latin-1")
                with self.lock: self.seen.append(line)
                a = self._answer(line)
                k.WriteFile(h, a, len(a), C.byref(n), None)
                k.FlushFileBuffers(h)
            k.DisconnectNamedPipe(h)
            k.CloseHandle(h)
        k.CloseHandle(nxt)

    def asked(self, prefix):
        with self.lock: return any(s.startswith(prefix) for s in self.seen)

    def posts(self):
        with self.lock: return [s for s in self.seen if s.startswith("POST")]

    def forget(self):
        with self.lock: self.seen.clear()

    def stop(self):
        self.quit = True
        h = k.CreateFileW(self.pipe, 0xC0000000, 0, None, 3, 0, None)  # wakes it to see it is over
        if h and h != W.HANDLE(-1).value: k.CloseHandle(h)
