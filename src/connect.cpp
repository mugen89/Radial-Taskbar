#include "connect.h"

#include <process.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <atomic>
#include <cwctype>

#include "json.h"
#include "shellutil.h"

namespace rt {

const char* const kDockerVerbs[4] = {"toggle", "open", "start", "restart"};
const char* const kRepoVerbs[5] = {"repo", "releases", "issues", "pulls", "actions"};

namespace {

// ---------------------------------------------------------------- the web, through WinHTTP
// Loaded when it is first needed, as for the logos of websites: the resident part never carries it otherwise.
struct Web {
  decltype(&WinHttpOpen) open = nullptr;
  decltype(&WinHttpSetTimeouts) timeouts = nullptr;
  decltype(&WinHttpSetOption) setOption = nullptr;
  decltype(&WinHttpCrackUrl) crack = nullptr;
  decltype(&WinHttpConnect) connect = nullptr;
  decltype(&WinHttpOpenRequest) request = nullptr;
  decltype(&WinHttpSendRequest) send = nullptr;
  decltype(&WinHttpReceiveResponse) receive = nullptr;
  decltype(&WinHttpQueryHeaders) headers = nullptr;
  decltype(&WinHttpReadData) read = nullptr;
  decltype(&WinHttpCloseHandle) close = nullptr;
  HINTERNET session = nullptr;

  bool start(DWORD timeoutMs) {
    HMODULE m = LoadLibraryExW(L"winhttp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    auto get = [&](auto& f, const char* n) {
      f = (std::remove_reference_t<decltype(f)>)(void*)GetProcAddress(m, n);
      return f != nullptr;
    };
    if (!get(open, "WinHttpOpen") || !get(timeouts, "WinHttpSetTimeouts") || !get(setOption, "WinHttpSetOption") || !get(crack, "WinHttpCrackUrl") ||
        !get(connect, "WinHttpConnect") || !get(request, "WinHttpOpenRequest") || !get(send, "WinHttpSendRequest") || !get(receive, "WinHttpReceiveResponse") ||
        !get(headers, "WinHttpQueryHeaders") || !get(read, "WinHttpReadData") || !get(close, "WinHttpCloseHandle"))
      return false;
    std::wstring agent = L"RadialTaskbar/" + widen(RT_VERSION_STR);  // nothing about the person or the PC
    session = open(agent.c_str(), 4 /* automatic proxy */, nullptr, nullptr, 0);
    if (!session) return false;
    int t = (int)timeoutMs;
    timeouts(session, t, t, t, t);
    return true;
  }
  ~Web() {
    if (session) close(session);
  }
};

struct Reply {
  bool reached = false;  // something answered at all
  int status = 0;
  std::string body;
  std::wstring err;
};

// One request over http or https. Redirects are not followed, so a token never travels anywhere else.
// `anyCertificate` is only for asking a page on this PC whether it is up yet: nothing is sent to it.
Reply webCall(const wchar_t* method, const std::wstring& url, const std::wstring& headers, DWORD timeoutMs, size_t limit, bool anyCertificate = false) {
  Reply r;
  Web w;
  if (!w.start(timeoutMs)) {
    r.err = L"Windows could not open a connection.";
    return r;
  }
  std::wstring hb(300, 0), pb(4200, 0), xb(4200, 0);
  URL_COMPONENTS c{};
  c.dwStructSize = sizeof c;
  c.lpszHostName = hb.data();
  c.dwHostNameLength = 299;
  c.lpszUrlPath = pb.data();
  c.dwUrlPathLength = 4199;
  c.lpszExtraInfo = xb.data();
  c.dwExtraInfoLength = 4199;
  if (url.size() > 4000 || !w.crack(url.c_str(), 0, 0, &c) || (c.nScheme != INTERNET_SCHEME_HTTP && c.nScheme != INTERNET_SCHEME_HTTPS)) {
    r.err = L"That address cannot be used.";
    return r;
  }
  bool secure = c.nScheme == INTERNET_SCHEME_HTTPS;
  std::wstring path = std::wstring(pb.c_str()) + xb.c_str();
  if (path.empty()) path = L"/";
  HINTERNET con = w.connect(w.session, hb.c_str(), c.nPort, 0);
  if (!con) {
    r.err = L"No connection. Is this PC online?";
    return r;
  }
  HINTERNET req = w.request(con, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
  if (req) {
    DWORD off = WINHTTP_DISABLE_REDIRECTS;
    w.setOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off);
    if (anyCertificate && secure) {
      DWORD f = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
      w.setOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &f, sizeof f);
    }
  }
  if (req && w.send(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
      w.receive(req, nullptr)) {
    DWORD st = 0, cb = sizeof st;
    w.headers(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &st, &cb, nullptr);
    r.reached = true;
    r.status = (int)st;
    static thread_local char buf[65536];
    for (;;) {
      DWORD got = 0;
      if (!w.read(req, buf, sizeof buf, &got) || !got) break;
      if (r.body.size() + got > limit) {
        r.err = L"The answer is far bigger than it should be.";
        r.reached = false;
        break;
      }
      r.body.append(buf, got);
    }
  } else if (r.err.empty()) {
    DWORD e = GetLastError();
    r.err = e == ERROR_WINHTTP_TIMEOUT ? L"No answer in time." : e == ERROR_WINHTTP_CANNOT_CONNECT ? L"Nothing answers at that address." : L"No connection. Is this PC online?";
  }
  if (req) w.close(req);
  w.close(con);
  return r;
}

std::string lowerA(std::string s) {
  for (auto& ch : s)
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
  return s;
}

std::string headerValue(const std::string& lowHead, const char* name) {
  std::string key = std::string("\r\n") + name + ":";
  size_t at = lowHead.find(key);
  if (at == std::string::npos) return {};
  at += key.size();
  size_t end = lowHead.find("\r\n", at);
  std::string v = lowHead.substr(at, end == std::string::npos ? std::string::npos : end - at);
  while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(0, 1);
  while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
  return v;
}

// ---------------------------------------------------------------- Docker's pipe
// Docker speaks HTTP/1.1 over a named pipe. The request asks it to close the connection after answering.
Reply pipeCall(const std::wstring& pipe, const char* method, const std::string& path, DWORD timeoutMs) {
  Reply r;
  double deadline = nowSec() + timeoutMs / 1000.0;
  HANDLE h = INVALID_HANDLE_VALUE;
  for (int tries = 0;; tries++) {
    // Identification only: the other end may see who asks, never act as us.
    h = CreateFileW(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (h != INVALID_HANDLE_VALUE) break;
    DWORD e = GetLastError();
    if (e == ERROR_PIPE_BUSY && tries < 4 && WaitNamedPipeW(pipe.c_str(), 1000)) continue;
    r.err = e == ERROR_FILE_NOT_FOUND || e == ERROR_PIPE_BUSY ? L"Docker is not running."
          : e == ERROR_ACCESS_DENIED                         ? L"Windows does not let this account talk to Docker."
                                                              : L"Docker could not be reached (error " + std::to_wstring(e) + L").";
    return r;
  }
  HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  bool late = false;
  DWORD ioErr = 0;
  auto io = [&](bool write, char* buf, DWORD n, DWORD& got) -> bool {
    OVERLAPPED ov{};
    ov.hEvent = ev;
    ResetEvent(ev);
    got = 0;
    ioErr = 0;
    BOOL ok = write ? WriteFile(h, buf, n, nullptr, &ov) : ReadFile(h, buf, n, nullptr, &ov);
    if (!ok && GetLastError() != ERROR_IO_PENDING) {
      ioErr = GetLastError();
      return false;
    }
    double left = deadline - nowSec();
    if (WaitForSingleObject(ev, left <= 0 ? 0 : (DWORD)(left * 1000.0)) != WAIT_OBJECT_0) {
      CancelIoEx(h, &ov);
      GetOverlappedResult(h, &ov, &got, TRUE);
      late = true;
      return false;
    }
    if (!GetOverlappedResult(h, &ov, &got, FALSE)) {
      ioErr = GetLastError();
      return ioErr == ERROR_MORE_DATA;
    }
    return true;
  };
  std::string req = std::string(method) + " " + path + " HTTP/1.1\r\nHost: docker\r\nUser-Agent: RadialTaskbar\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
  DWORD got = 0;
  if (!ev || !io(true, req.data(), (DWORD)req.size(), got) || got != req.size()) {
    r.err = late ? L"Docker did not answer in time." : L"Docker could not be asked.";
  } else {
    std::string raw;
    static thread_local char buf[65536];
    bool eof = false;
    for (;;) {
      if (!io(false, buf, sizeof buf, got)) {
        if (late) break;
        eof = true;  // the other end closed the pipe: what came is the whole answer
      } else {
        raw.append(buf, got);
        if (!got) eof = true;
      }
      if (raw.size() > (32u << 20)) {
        r.err = L"Docker's answer is far bigger than it should be.";
        break;
      }
      int st = 0;
      std::string body;
      int k = docker::parseHttp(raw, eof, st, body);
      if (k == 1) {
        r.reached = true;
        r.status = st;
        r.body = std::move(body);
        break;
      }
      if (k < 0 || eof) {
        r.err = raw.empty() ? L"Docker closed the connection without an answer." : L"Docker's answer could not be read.";
        break;
      }
    }
    if (!r.reached && r.err.empty()) r.err = L"Docker did not answer in time.";
  }
  if (ev) CloseHandle(ev);
  CloseHandle(h);
  return r;
}

// The pipe or address that answered last time is asked first.
SRWLOCK g_engineLock = SRWLOCK_INIT;
std::wstring g_engine;

std::vector<std::wstring> endpoints(const std::wstring& setting) {
  std::wstring h = trim(setting);
  if (h.empty()) {
    wchar_t env[512];
    DWORD n = GetEnvironmentVariableW(L"DOCKER_HOST", env, 512);
    if (n && n < 512) h = trim(env);
  }
  if (!h.empty()) {
    std::wstring e = docker::endpointFor(h);
    if (e.empty()) return {};
    return {e};
  }
  return {L"\\\\.\\pipe\\docker_engine", L"\\\\.\\pipe\\dockerDesktopLinuxEngine"};
}

Reply engineCall(const std::wstring& setting, const char* method, const std::string& path, DWORD timeoutMs) {
  std::vector<std::wstring> eps = endpoints(setting);
  Reply first;
  if (eps.empty()) {
    first.err = trim(setting).empty() ? L"Windows names a Docker address (DOCKER_HOST) that cannot be used here. Set one in Connectors."
                                      : L"The Docker address set in Connectors cannot be used.";
    return first;
  }
  AcquireSRWLockShared(&g_engineLock);
  std::wstring known = g_engine;
  ReleaseSRWLockShared(&g_engineLock);
  std::stable_partition(eps.begin(), eps.end(), [&](const std::wstring& e) { return e == known; });
  for (size_t i = 0; i < eps.size(); i++) {
    const std::wstring& e = eps[i];
    Reply r = e.rfind(L"\\\\", 0) == 0 ? pipeCall(e, method, path, timeoutMs) : webCall(widen(method).c_str(), e + widen(path), L"", timeoutMs, 32u << 20);
    if (r.reached) {
      if (e != known) {
        AcquireSRWLockExclusive(&g_engineLock);
        g_engine = e;
        ReleaseSRWLockExclusive(&g_engineLock);
      }
      return r;
    }
    if (i == 0) first = r;
  }
  return first;
}

std::wstring engineMessage(const Reply& r) {
  Json j;
  std::wstring m;
  if (Json::parse(r.body, j) && j.isObj()) m = trim(widen(j.str("message")));
  if (m.empty()) m = L"Docker answered " + std::to_wstring(r.status) + L".";
  if (m.size() > 220) m = m.substr(0, 217) + L"...";
  return m;
}

bool validId(const std::string& id) {
  if (id.size() < 12 || id.size() > 64) return false;
  for (char ch : id)
    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
  return true;
}

std::wstring shortImage(const std::wstring& image) {
  if (image.rfind(L"sha256:", 0) == 0) return image.substr(0, 19);
  std::wstring s = image;
  if (s.size() > 7 && s.compare(s.size() - 7, 7, L":latest") == 0) s.resize(s.size() - 7);
  return s;
}

// ---------------------------------------------------------------- secrets
struct Crypt {
  decltype(&CryptProtectData) protect = nullptr;
  decltype(&CryptUnprotectData) unprotect = nullptr;
  bool start() {
    HMODULE m = LoadLibraryExW(L"crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    protect = (decltype(protect))(void*)GetProcAddress(m, "CryptProtectData");
    unprotect = (decltype(unprotect))(void*)GetProcAddress(m, "CryptUnprotectData");
    return protect && unprotect;
  }
};
const char kEntropy[] = "Radial Taskbar connectors";

// ---------------------------------------------------------------- clicking
SRWLOCK g_replyLock = SRWLOCK_INIT;
HWND g_replyTo = nullptr;
UINT g_replyMsg = 0;

void tell(const std::wstring& title, const std::wstring& text, bool error) {
  AcquireSRWLockShared(&g_replyLock);
  HWND h = g_replyTo;
  UINT m = g_replyMsg;
  ReleaseSRWLockShared(&g_replyLock);
  if (!h) return;
  auto* n = new ServiceNote{title, text, error};
  if (!PostMessageW(h, m, 0, (LPARAM)n)) delete n;
}

void openAddress(const std::wstring& url) {
  Pin web;
  web.kind = Pin::Kind::Url;
  web.target = url;
  launchPin(web);
}

// A container's page is often a moment behind the container itself. Any answer at all means it listens.
bool pageAnswers(const std::wstring& url, double seconds) {
  double end = nowSec() + seconds;
  for (;;) {
    if (webCall(L"GET", url, L"", 2500, 1u << 20, true).reached) return true;
    if (nowSec() > end) return false;
    Sleep(1000);
  }
}

struct DockerJob {
  Pin pin;
  Connectors cfg;
  std::string verb;
};

unsigned __stdcall dockerThread(void* arg) {
  std::unique_ptr<DockerJob> j((DockerJob*)arg);
  const Pin& pin = j->pin;
  const Connectors& c = j->cfg;
  std::string verb = j->verb.empty() ? kDockerVerbs[(int)dockerClickFor(pin, c)] : j->verb;
  std::wstring who = pin.name.empty() ? pin.target : pin.name;
  docker::Listing l = docker::list(c.dockerHost);
  if (!l.ok && verb != "stop" && c.dockerLaunch && trim(c.dockerHost).empty()) {
    std::wstring exe = docker::desktopExe();
    if (!exe.empty()) {
      tell(who, L"Starting Docker Desktop first. This can take a minute.", false);
      ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNOACTIVATE);
      for (double end = nowSec() + 180; !l.ok && nowSec() < end;) {
        Sleep(2000);
        l = docker::list(c.dockerHost);
      }
    }
  }
  if (!l.ok) {
    tell(who, l.err.empty() ? L"Docker is not running." : l.err, true);
    return 0;
  }
  bool project = pin.target.rfind(L"compose:", 0) == 0;
  std::vector<const docker::Container*> ts = docker::targets(l, pin.target);
  if (ts.empty()) {
    tell(who, project ? L"Docker has no containers of the Compose project " + pin.target.substr(8) + L"." : L"Docker has no container called " + pin.target + L".", true);
    return 0;
  }
  bool up = false;
  for (auto* t : ts) up |= t->running();
  if (verb == "toggle") verb = up ? "stop" : "start";
  bool page = verb == "open" || verb == "page";
  if (page) verb = "start";
  std::vector<const docker::Container*> order = ts;  // started in the order they were made, so what others need comes first
  if (verb == "stop") std::reverse(order.begin(), order.end());
  int done = 0;
  std::wstring err;
  for (auto* t : order) {
    if ((verb == "start" && t->running()) || (verb == "stop" && !t->running())) continue;
    std::wstring e;
    if (docker::act(c.dockerHost, t->id, verb.c_str(), e)) done++;
    else if (err.empty()) err = e;
  }
  const wchar_t* word = verb == "stop" ? L"stop" : verb == "restart" ? L"restart" : L"start";
  if (!err.empty()) {
    tell(who, std::wstring(L"Could not ") + word + L" it: " + err, true);
    return 0;
  }
  if (page) {
    std::wstring url = docker::pageOf(ts);
    if (url.empty()) {
      tell(who, done ? L"Started. It has no web page to open." : L"It is running, but has no web page to open.", !done);
      return 0;
    }
    if (done) pageAnswers(url, 90);
    openAddress(url);
    if (done) tell(who, L"Started, and its page is open.", false);
    return 0;
  }
  if (!done) tell(who, verb == "stop" ? L"It was not running." : L"It was running already.", false);
  else tell(who, verb == "stop" ? L"Stopped." : verb == "restart" ? L"Restarted." : L"Started.", false);
  return 0;
}

std::atomic<bool> g_asking{false};

}  // namespace

// ================================================================ Docker
namespace docker {

std::wstring endpointFor(const std::wstring& setting) {
  std::wstring h = trim(setting), low = toLower(h);
  auto pipeName = [](const std::wstring& n) {
    if (n.empty() || n.size() > 200) return false;
    for (wchar_t ch : n)
      if (!iswalnum(ch) && ch != L'_' && ch != L'-' && ch != L'.') return false;
    return true;
  };
  if (low.rfind(L"npipe://", 0) == 0 || low.rfind(L"\\\\.\\pipe\\", 0) == 0) {
    std::wstring rest = low.rfind(L"npipe://", 0) == 0 ? h.substr(8) : h;
    for (auto& ch : rest)
      if (ch == L'/') ch = L'\\';
    while (!rest.empty() && rest[0] == L'\\') rest.erase(0, 1);
    if (toLower(rest).rfind(L".\\pipe\\", 0) != 0) return {};
    std::wstring name = rest.substr(7);
    return pipeName(name) ? L"\\\\.\\pipe\\" + name : std::wstring();
  }
  std::wstring web;
  if (low.rfind(L"tcp://", 0) == 0) web = L"http://" + h.substr(6);
  else if (low.rfind(L"http://", 0) == 0 || low.rfind(L"https://", 0) == 0) web = h;
  else if (h.find(L"://") == std::wstring::npos && h.find(L':') != std::wstring::npos) web = L"http://" + h;
  else return {};
  while (!web.empty() && web.back() == L'/') web.pop_back();
  if (web.find_first_of(L" \t\r\n\"<>") != std::wstring::npos || web.size() > 300) return {};
  return web;
}

int unchunk(std::string_view in, std::string& out) {
  out.clear();
  size_t i = 0;
  for (;;) {
    size_t eol = in.find("\r\n", i);
    if (eol == std::string_view::npos) return in.size() - i > 64 ? -1 : 0;
    uint64_t n = 0;
    bool any = false;
    for (size_t k = i; k < eol; k++) {
      char ch = in[k];
      int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
      if (d < 0) {
        if (ch == ';' || ch == ' ' || ch == '\t') break;  // chunk extensions
        return -1;
      }
      n = n * 16 + (uint64_t)d;
      any = true;
      if (n > (64u << 20)) return -1;
    }
    if (!any) return -1;
    i = eol + 2;
    if (n == 0) return 1;  // what may follow (trailers) says nothing about the body
    if (in.size() < i + n + 2) return 0;
    out.append(in.data() + i, (size_t)n);
    i += (size_t)n;
    if (in.compare(i, 2, "\r\n") != 0) return -1;
    i += 2;
  }
}

int parseHttp(const std::string& raw, bool eof, int& status, std::string& body) {
  size_t he = raw.find("\r\n\r\n");
  if (he == std::string::npos) return eof || raw.size() > 65536 ? -1 : 0;
  if (raw.compare(0, 5, "HTTP/") != 0) return -1;
  size_t sp = raw.find(' ');
  if (sp == std::string::npos || sp > he) return -1;
  status = atoi(raw.c_str() + sp + 1);
  if (status < 100 || status > 599) return -1;
  std::string head = lowerA(raw.substr(0, he + 2));
  std::string_view rest(raw.data() + he + 4, raw.size() - he - 4);
  body.clear();
  if (status < 200 || status == 204 || status == 304) return 1;
  if (headerValue(head, "transfer-encoding").find("chunked") != std::string::npos) {
    int u = unchunk(rest, body);
    return u == 0 && eof ? -1 : u;
  }
  std::string len = headerValue(head, "content-length");
  if (!len.empty()) {
    char* end = nullptr;
    unsigned long long n = strtoull(len.c_str(), &end, 10);
    if (end == len.c_str() || n > (64u << 20)) return -1;
    if (rest.size() < n) return eof ? -1 : 0;
    body.assign(rest.data(), (size_t)n);
    return 1;
  }
  if (!eof) return 0;
  body.assign(rest);
  return 1;
}

bool parseList(const std::string& json, std::vector<Container>& out) {
  Json j;
  if (!Json::parse(json, j) || !j.isArr()) return false;
  for (auto& e : j.a) {
    if (!e.isObj()) continue;
    Container c;
    c.id = e.str("Id");
    if (auto n = e.find("Names"); n && n->isArr() && !n->a.empty() && n->a[0].t == Json::T::Str) c.name = widen(n->a[0].s);
    if (!c.name.empty() && c.name[0] == L'/') c.name.erase(0, 1);
    c.image = widen(e.str("Image"));
    c.state = toLower(widen(e.str("State")));
    c.status = widen(e.str("Status"));
    c.created = e.num("Created", 0);
    if (auto lb = e.find("Labels"); lb && lb->isObj()) {
      c.project = widen(lb->str("com.docker.compose.project"));
      c.service = widen(lb->str("com.docker.compose.service"));
    }
    if (auto ps = e.find("Ports"); ps && ps->isArr())
      for (auto& p : ps->a) {
        int pub = (int)p.num("PublicPort", 0);
        if (pub > 0 && pub < 65536 && p.str("Type", "tcp") == "tcp" && std::find(c.ports.begin(), c.ports.end(), pub) == c.ports.end()) c.ports.push_back(pub);
      }
    std::sort(c.ports.begin(), c.ports.end());
    if (!validId(c.id) || c.name.empty()) continue;
    out.push_back(std::move(c));
  }
  return true;
}

Listing list(const std::wstring& host) {
  Listing l;
  Reply r = engineCall(host, "GET", "/containers/json?all=1", 8000);
  if (!r.reached) {
    l.err = r.err;
    return l;
  }
  if (r.status != 200) {
    l.err = engineMessage(r);
    return l;
  }
  if (!parseList(r.body, l.list)) {
    l.err = L"Docker's answer could not be read.";
    return l;
  }
  l.ok = true;
  return l;
}

bool act(const std::wstring& host, const std::string& id, const char* verb, std::wstring& err) {
  if (!validId(id) || (strcmp(verb, "start") && strcmp(verb, "stop") && strcmp(verb, "restart"))) {
    err = L"That is not something Docker can be asked.";
    return false;
  }
  std::string path = "/containers/" + id + "/" + verb;
  if (strcmp(verb, "start")) path += "?t=10";  // ten seconds to finish its work, as the docker command gives it
  Reply r = engineCall(host, "POST", path, 90000);
  if (!r.reached) {
    err = r.err;
    return false;
  }
  if (r.status == 204 || r.status == 304 || r.status == 200) return true;
  err = engineMessage(r);
  return false;
}

std::vector<const Container*> targets(const Listing& l, const std::wstring& target) {
  std::vector<const Container*> out;
  if (target.rfind(L"compose:", 0) == 0) {
    std::wstring p = target.substr(8);
    for (auto& c : l.list)
      if (!p.empty() && c.project == p) out.push_back(&c);
    std::stable_sort(out.begin(), out.end(), [](const Container* a, const Container* b) { return a->created < b->created; });
    return out;
  }
  for (auto& c : l.list)
    if (c.name == target) return {&c};
  for (auto& c : l.list)
    if (toLower(c.name) == toLower(target)) return {&c};
  return out;
}

std::wstring pageOf(const Container& c) {
  // Ports that carry something other than web pages: databases, queues, mail, remote shells.
  static const int notWeb[] = {21, 22, 23, 25, 53, 110, 143, 389, 445, 465, 587, 636, 993, 995, 1433, 1521, 1883, 2181, 2375, 2376, 3306, 3389, 4222,
                               5432, 5433, 5672, 6379, 6380, 7000, 7001, 8883, 9042, 9092, 9093, 11211, 25565, 26257, 27017, 27018, 28015};
  for (int p : c.ports) {
    if (std::find(std::begin(notWeb), std::end(notWeb), p) != std::end(notWeb)) continue;
    bool tls = p == 443 || p == 8443 || p == 9443;
    std::wstring u = tls ? L"https://localhost" : L"http://localhost";
    if (!((p == 80 && !tls) || (p == 443 && tls))) u += L":" + std::to_wstring(p);
    return u;
  }
  return {};
}

// The name Docker Desktop shows, without the number Compose adds to a name it made up ("pgstack-postgres-1"). A
// service named like its project goes by that name alone ("n8n-n8n-1" is "n8n").
std::wstring displayName(const Container& c) {
  if (!c.project.empty() && !c.service.empty())
    for (wchar_t sep : {L'-', L'_'}) {
      std::wstring made = c.project + sep + c.service + sep;
      if (c.name.size() > made.size() && c.name.compare(0, made.size(), made) == 0 &&
          std::all_of(c.name.begin() + (ptrdiff_t)made.size(), c.name.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; }))
        return c.service == c.project ? c.service : c.project + sep + c.service;
    }
  return c.name;
}

std::wstring pageOf(const std::vector<const Container*>& ts) {
  for (auto* t : ts)  // the service a project is named after is usually the one with the page people want
    if (t->service == t->project || t->name == t->project)
      if (std::wstring p = pageOf(*t); !p.empty()) return p;
  for (auto* t : ts)
    if (std::wstring p = pageOf(*t); !p.empty()) return p;
  return {};
}

std::wstring desktopExe() {
  static const std::wstring found = [] {
    for (const wchar_t* p : {L"%ProgramFiles%\\Docker\\Docker\\Docker Desktop.exe", L"%LOCALAPPDATA%\\Programs\\Docker\\Docker\\Docker Desktop.exe"}) {
      std::wstring f = expandEnv(p);
      if (fileExists(f)) return f;
    }
    return std::wstring();
  }();
  return found;
}

}  // namespace docker

// ================================================================ GitHub
namespace github {
namespace {
const wchar_t* const kApi = L"https://api.github.com";

std::wstring askHeaders(const std::string& token) {
  std::wstring h = L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
  if (!token.empty()) h += L"Authorization: Bearer " + widen(token) + L"\r\n";
  return h;
}

std::wstring failure(const Reply& r, bool token, const std::wstring& user) {
  if (!r.reached) return r.err.empty() ? L"GitHub could not be reached. Is this PC online?" : r.err;
  switch (r.status) {
    case 401: return L"GitHub did not accept the token. It may have expired or been withdrawn.";
    case 403:
    case 429:
      if (lowerA(r.body).find("rate limit") != std::string::npos)
        return token ? L"GitHub asks to wait a while: too many questions this hour." : L"GitHub asks to wait a while: too many questions this hour. A token raises the limit.";
      return L"The token is not allowed to read repositories.";
    case 404: return token ? L"GitHub did not find that." : L"There is no GitHub account called " + user + L".";
  }
  return L"GitHub answered " + std::to_wstring(r.status) + L".";
}
}  // namespace

bool validUser(const std::wstring& u) {
  if (u.empty() || u.size() > 39 || u.front() == L'-' || u.back() == L'-') return false;
  for (wchar_t ch : u)
    if (!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') || ch == L'-')) return false;
  return true;
}

bool validFull(const std::wstring& full) {
  size_t slash = full.find(L'/');
  if (slash == std::wstring::npos || full.find(L'/', slash + 1) != std::wstring::npos) return false;
  std::wstring owner = full.substr(0, slash), name = full.substr(slash + 1);
  if (!validUser(owner) || name.empty() || name.size() > 100 || name == L"." || name == L"..") return false;
  for (wchar_t ch : name)
    if (!((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9') || ch == L'-' || ch == L'_' || ch == L'.')) return false;
  return true;
}

bool validToken(const std::string& t) {
  if (t.size() < 20 || t.size() > 255) return false;
  for (char ch : t)
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) return false;
  return true;
}

std::wstring urlFor(const std::wstring& full, RepoOpens what) {
  if (!validFull(full)) return {};
  static const wchar_t* const tail[] = {L"", L"/releases", L"/issues", L"/pulls", L"/actions"};
  return L"https://github.com/" + full + tail[clampi((int)what, 0, 4)];
}

bool parseRepos(const std::string& json, std::vector<Repo>& out) {
  Json j;
  if (!Json::parse(json, j) || !j.isArr()) return false;
  for (auto& e : j.a) {
    if (!e.isObj()) continue;
    Repo r;
    r.full = widen(e.str("full_name"));
    if (!validFull(r.full)) continue;
    r.desc = trim(widen(e.str("description")));
    if (r.desc.size() > 200) r.desc = r.desc.substr(0, 197) + L"...";
    r.lang = widen(e.str("language"));
    r.priv = e.flag("private", false);
    r.fork = e.flag("fork", false);
    r.archived = e.flag("archived", false);
    out.push_back(std::move(r));
  }
  return true;
}

bool whoAmI(const std::string& token, std::wstring& login, std::wstring& err) {
  if (!validToken(token)) {
    err = L"That does not look like a GitHub token.";
    return false;
  }
  Reply r = webCall(L"GET", std::wstring(kApi) + L"/user", askHeaders(token), 15000, 1u << 20);
  if (!r.reached || r.status != 200) {
    err = failure(r, true, {});
    return false;
  }
  Json j;
  login = Json::parse(r.body, j) && j.isObj() ? widen(j.str("login")) : std::wstring();
  if (!validUser(login)) {
    err = L"GitHub's answer could not be read.";
    return false;
  }
  return true;
}

Listing list(const std::string& token, const std::wstring& user) {
  Listing l;
  std::wstring base;
  if (!token.empty()) {
    if (!whoAmI(token, l.login, l.err)) return l;
    base = L"/user/repos?per_page=100&sort=pushed&affiliation=owner,collaborator,organization_member";
  } else if (validUser(user)) {
    base = L"/users/" + user + L"/repos?per_page=100&sort=pushed&type=owner";
    l.login = user;
  } else {
    l.err = user.empty() ? L"Add your GitHub user name or a token in Connectors first." : L"That is not a GitHub user name.";
    return l;
  }
  for (int page = 1; page <= 10; page++) {  // a thousand is plenty for a launcher
    Reply r = webCall(L"GET", kApi + base + L"&page=" + std::to_wstring(page), askHeaders(token), 20000, 16u << 20);
    if (!r.reached || r.status != 200) {
      l.err = failure(r, !token.empty(), user);
      if (l.list.empty()) return l;
      break;  // keep what came
    }
    std::vector<Repo> got;
    if (!parseRepos(r.body, got)) {
      l.err = L"GitHub's answer could not be read.";
      if (l.list.empty()) return l;
      break;
    }
    l.list.insert(l.list.end(), got.begin(), got.end());
    if (got.size() < 100) break;
  }
  l.ok = true;
  return l;
}

}  // namespace github

// ================================================================ secrets
std::string protectSecret(const std::string& plain) {
  Crypt c;
  if (plain.empty() || !c.start()) return {};
  DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()}, ent{(DWORD)(sizeof kEntropy - 1), (BYTE*)kEntropy}, out{};
  if (!c.protect(&in, L"Radial Taskbar", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
  std::string blob((const char*)out.pbData, out.cbData);
  LocalFree(out.pbData);
  return "dpapi:" + base64(blob);
}

bool unprotectSecret(const std::string& stored, std::string& plain) {
  plain.clear();
  std::string blob;
  Crypt c;
  if (stored.rfind("dpapi:", 0) != 0 || !unbase64(stored.substr(6), blob) || blob.empty() || !c.start()) return false;
  DATA_BLOB in{(DWORD)blob.size(), (BYTE*)blob.data()}, ent{(DWORD)(sizeof kEntropy - 1), (BYTE*)kEntropy}, out{};
  if (!c.unprotect(&in, nullptr, &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
  plain.assign((const char*)out.pbData, out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return true;
}

// ================================================================ pinning
std::vector<ServiceItem> dockerItems(const docker::Listing& l) {
  std::vector<ServiceItem> out, boxes;
  std::map<std::wstring, std::pair<int, int>> projects;  // name: containers, running
  for (auto& c : l.list) {
    if (!c.project.empty()) {
      auto& p = projects[c.project];
      p.first++;
      p.second += c.running();
    }
    ServiceItem it;
    it.service = "docker";
    it.target = c.name;
    it.name = docker::displayName(c);
    it.running = c.running();
    it.page = docker::pageOf(c);
    it.sub = shortImage(c.image) + (it.running ? L" \x00B7 Running" : L" \x00B7 Stopped");
    if (!c.project.empty()) it.sub += L" \x00B7 " + c.project;
    it.find = toLower(it.name + L" " + c.name + L" " + c.image + L" " + c.project + (it.running ? L" running" : L" stopped"));
    boxes.push_back(std::move(it));
  }
  for (auto& [name, n] : projects) {
    if (n.first < 2) continue;  // a project of one container is that container
    ServiceItem it;
    it.service = "docker";
    it.project = true;
    it.target = L"compose:" + name;
    it.name = name;
    it.running = n.second > 0;
    it.sub = L"Compose project \x00B7 " + std::to_wstring(n.first) + L" containers" +
             (!n.second ? std::wstring(L", stopped") : n.second == n.first ? std::wstring(L", all running") : L", " + std::to_wstring(n.second) + L" running");
    it.find = toLower(name + L" compose project" + (it.running ? L" running" : L" stopped"));
    it.page = docker::pageOf(docker::targets(l, it.target));
    out.push_back(std::move(it));
  }
  std::stable_sort(boxes.begin(), boxes.end(), [](const ServiceItem& a, const ServiceItem& b) { return toLower(a.name) < toLower(b.name); });
  out.insert(out.end(), std::make_move_iterator(boxes.begin()), std::make_move_iterator(boxes.end()));
  return out;
}

std::vector<ServiceItem> githubItems(const github::Listing& l) {
  std::vector<ServiceItem> out;
  for (auto& r : l.list) {
    ServiceItem it;
    it.service = "github";
    it.target = r.full;
    size_t slash = r.full.find(L'/');
    it.name = r.full.substr(slash + 1);
    it.priv = r.priv;
    it.sub = r.full.substr(0, slash);
    if (r.priv) it.sub += L" \x00B7 Private";
    if (r.fork) it.sub += L" \x00B7 Fork";
    if (r.archived) it.sub += L" \x00B7 Archived";
    if (!r.desc.empty()) it.sub += L" \x00B7 " + r.desc;
    it.find = toLower(r.full + L" " + r.desc + L" " + r.lang + (r.priv ? L" private" : L" public"));
    out.push_back(std::move(it));
  }
  return out;
}

Pin servicePin(const ServiceItem& it) {
  Pin p;
  p.id = newId();
  p.kind = Pin::Kind::Service;
  p.service = it.service;
  p.target = it.target;
  p.name = it.name;
  return p;
}

std::wstring serviceTitle(const std::string& service) {
  if (service == "docker") return L"Docker";
  if (service == "github") return L"GitHub";
  return widen(service);
}

std::wstring serviceSubtitle(const Pin& p) {
  if (p.service == "docker")
    return p.target.rfind(L"compose:", 0) == 0 ? L"Docker \x00B7 Compose project " + p.target.substr(8) : L"Docker \x00B7 Container " + p.target;
  if (p.service == "github") return L"GitHub \x00B7 " + p.target;
  return serviceTitle(p.service) + L" \x00B7 " + p.target;
}

std::wstring serviceIconFile(const Pin& p) { return p.kind == Pin::Kind::Service && p.service == "docker" ? docker::desktopExe() : std::wstring(); }

DockerClick dockerClickFor(const Pin& p, const Connectors& c) {
  for (int i = 0; i < 4; i++)
    if (p.action == kDockerVerbs[i]) return (DockerClick)i;
  return c.dockerClick;
}

RepoOpens repoOpensFor(const Pin& p, const Connectors& c) {
  for (int i = 0; i < 5; i++)
    if (p.action == kRepoVerbs[i]) return (RepoOpens)i;
  return c.repoOpens;
}

// ================================================================ clicking
void serviceReplyTo(HWND h, UINT msg) {
  AcquireSRWLockExclusive(&g_replyLock);
  g_replyTo = h;
  g_replyMsg = msg;
  ReleaseSRWLockExclusive(&g_replyLock);
}

bool launchService(const Pin& pin, const Connectors& c, const std::string& verb) {
  if (pin.kind != Pin::Kind::Service || !c.on(pin.service)) return false;
  if (pin.service == "github") {
    RepoOpens what = repoOpensFor(pin, c);
    for (int i = 0; i < 5; i++)
      if (verb == kRepoVerbs[i]) what = (RepoOpens)i;
    std::wstring url = github::urlFor(pin.target, what);
    if (url.empty()) return false;
    openAddress(url);
    return true;
  }
  if (pin.service == "docker") {
    if (pin.target.empty()) return false;
    auto* j = new DockerJob{pin, c, verb};
    uintptr_t t = _beginthreadex(nullptr, 0, dockerThread, j, 0, nullptr);
    if (!t) {
      delete j;
      return false;
    }
    CloseHandle((HANDLE)t);
    return true;
  }
  return false;
}

// ================================================================ what runs
bool wantsDockerStates(const Connectors& c, const std::vector<Pin>& pins) {
  if (!c.docker || !c.dockerMarks) return false;
  for (auto& p : pins) {
    if (p.kind == Pin::Kind::Service && p.service == "docker") return true;
    for (auto& k : p.children)
      if (k.kind == Pin::Kind::Service && k.service == "docker") return true;
  }
  return false;
}

void askDockerStates(const std::wstring& host, HWND notify, UINT msg, uint32_t serial) {
  if (g_asking.exchange(true)) return;
  struct Ask {
    std::wstring host;
    HWND notify;
    UINT msg;
    uint32_t serial;
  };
  auto* a = new Ask{host, notify, msg, serial};
  auto work = [](void* p) -> unsigned {
    std::unique_ptr<Ask> a((Ask*)p);
    auto* s = new DockerStates;
    s->serial = a->serial;
    s->l = docker::list(a->host);
    s->at = nowSec();
    g_asking = false;
    if (!PostMessageW(a->notify, a->msg, 0, (LPARAM)s)) delete s;
    return 0;
  };
  uintptr_t t = _beginthreadex(nullptr, 0, work, a, 0, nullptr);
  if (t) {
    CloseHandle((HANDLE)t);
    return;
  }
  delete a;
  g_asking = false;
}

}  // namespace rt
