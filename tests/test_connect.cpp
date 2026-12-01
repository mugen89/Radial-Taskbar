// Connectors: Docker's answers and requests (against a stand-in engine on a pipe of its own, never the real Docker),
// GitHub names and addresses, secrets, and service pins in the settings file.
// Run with RADIALTASKBAR_DATA pointing at an empty folder.
#include <cstdio>

#include "config.h"
#include "connect.h"
#include "json.h"
#include "shellutil.h"

using namespace rt;

static int bad = 0;
static void check(const std::string& n, bool ok) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", n.c_str());
  if (!ok) bad++;
}

// ---------------------------------------------------------------- a stand-in Docker engine
static const char kWeb[] = "1111111111111111111111111111111111111111111111111111111111111111";
static const char kDb[] = "2222222222222222222222222222222222222222222222222222222222222222";
static const char kSolo[] = "3333333333333333333333333333333333333333333333333333333333333333";
static const char kBroken[] = "4444444444444444444444444444444444444444444444444444444444444444";

static std::string listJson() {
  std::string s = "[";
  s += std::string("{\"Id\":\"") + kWeb + "\",\"Names\":[\"/stack-web-1\"],\"Image\":\"nginx:latest\",\"State\":\"running\",\"Status\":\"Up 2 hours\",\"Created\":200,"
       "\"Ports\":[{\"IP\":\"0.0.0.0\",\"PrivatePort\":80,\"PublicPort\":8080,\"Type\":\"tcp\"},{\"IP\":\"::\",\"PrivatePort\":80,\"PublicPort\":8080,\"Type\":\"tcp\"}],"
       "\"Labels\":{\"com.docker.compose.project\":\"stack\",\"com.docker.compose.service\":\"web\"}},";
  s += std::string("{\"Id\":\"") + kDb + "\",\"Names\":[\"/stack-db-1\"],\"Image\":\"postgres:16\",\"State\":\"exited\",\"Status\":\"Exited (0) 3 days ago\",\"Created\":100,"
       "\"Ports\":[{\"IP\":\"0.0.0.0\",\"PrivatePort\":5432,\"PublicPort\":5432,\"Type\":\"tcp\"}],"
       "\"Labels\":{\"com.docker.compose.project\":\"stack\",\"com.docker.compose.service\":\"db\"}},";
  s += std::string("{\"Id\":\"") + kSolo + "\",\"Names\":[\"/solo\"],\"Image\":\"sha256:0123456789abcdef0123456789abcdef\",\"State\":\"exited\",\"Created\":300,"
       "\"Ports\":[{\"PrivatePort\":9000,\"Type\":\"tcp\"}],\"Labels\":{}},";
  s += std::string("{\"Id\":\"") + kBroken + "\",\"Names\":[\"/broken\"],\"Image\":\"busybox\",\"State\":\"exited\",\"Created\":400,\"Ports\":[],\"Labels\":null},";
  s += "{\"Id\":\"not-hex\",\"Names\":[\"/ignored\"],\"State\":\"running\"}]";
  return s;
}

struct Engine {
  std::wstring pipe;
  HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  CRITICAL_SECTION cs;
  std::vector<std::string> seen;  // request lines, in order
  bool quit = false;
  Engine() { InitializeCriticalSection(&cs); }
  std::vector<std::string> requests() {
    EnterCriticalSection(&cs);
    auto v = seen;
    LeaveCriticalSection(&cs);
    return v;
  }
  void forget() {
    EnterCriticalSection(&cs);
    seen.clear();
    LeaveCriticalSection(&cs);
  }
};

static std::string answerFor(const std::string& line) {
  auto reply = [](const char* status, const std::string& body, bool chunked) {
    std::string r = std::string("HTTP/1.1 ") + status + "\r\nContent-Type: application/json\r\nApi-Version: 1.47\r\n";
    if (!chunked) return r + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
    // two pieces, the first with an extension, as a server may send them
    size_t half = body.size() / 2;
    char a[32], b[32];
    snprintf(a, sizeof a, "%zx;name=x\r\n", half);
    snprintf(b, sizeof b, "%zX\r\n", body.size() - half);
    return r + "Transfer-Encoding: chunked\r\n\r\n" + a + body.substr(0, half) + "\r\n" + b + body.substr(half) + "\r\n0\r\n\r\n";
  };
  if (line.rfind("GET /containers/json?all=1 ", 0) == 0) return reply("200 OK", listJson(), true);
  if (line.find(kBroken) != std::string::npos) return reply("500 Internal Server Error", "{\"message\":\"driver failed programming external connectivity\"}", false);
  if (line.rfind("POST /containers/", 0) == 0) return "HTTP/1.1 204 No Content\r\n\r\n";
  return reply("404 Not Found", "{\"message\":\"page not found\"}", false);
}

static DWORD WINAPI engineThread(void* p) {
  auto* e = (Engine*)p;
  auto listen = [&] { return CreateNamedPipeW(e->pipe.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, nullptr); };
  // Like Docker, there is always one end waiting: the next is made before the one in use is closed.
  HANDLE next = listen();
  if (next == INVALID_HANDLE_VALUE) return 1;
  SetEvent(e->ready);
  while (!e->quit) {
    HANDLE h = next;
    BOOL ok = ConnectNamedPipe(h, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    next = listen();
    if (next == INVALID_HANDLE_VALUE) return 1;
    if (ok && !e->quit) {
      std::string got;
      char buf[4096];
      DWORD n = 0;
      while (got.find("\r\n\r\n") == std::string::npos && ReadFile(h, buf, sizeof buf, &n, nullptr) && n) got.append(buf, n);
      std::string line = got.substr(0, got.find("\r\n"));
      EnterCriticalSection(&e->cs);
      e->seen.push_back(line);
      LeaveCriticalSection(&e->cs);
      std::string a = answerFor(line);
      // in small pieces, so the reader has to put them together
      for (size_t i = 0; i < a.size(); i += 37) {
        DWORD w = 0;
        WriteFile(h, a.data() + i, (DWORD)std::min<size_t>(37, a.size() - i), &w, nullptr);
      }
      FlushFileBuffers(h);
    }
    DisconnectNamedPipe(h);
    CloseHandle(h);
  }
  CloseHandle(next);
  return 0;
}

// ---------------------------------------------------------------- notes from clicks
static std::vector<ServiceNote> g_notes;
static LRESULT CALLBACK noteProc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_APP + 5) {
    std::unique_ptr<ServiceNote> n((ServiceNote*)l);
    g_notes.push_back(*n);
    return 0;
  }
  return DefWindowProcW(h, m, w, l);
}
static bool waitNote(size_t count, DWORD ms) {
  for (DWORD t = GetTickCount(); GetTickCount() - t < ms;) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    if (g_notes.size() >= count) return true;
    Sleep(10);
  }
  return false;
}

int main() {
  if (!GetEnvironmentVariableW(L"RADIALTASKBAR_DATA", nullptr, 0)) {
    printf("set RADIALTASKBAR_DATA first\n");
    return 99;
  }
  OleInitialize(nullptr);

  // ---- HTTP pieces
  {
    std::string out;
    check("unchunk: whole", docker::unchunk("4\r\nWiki\r\n5;x=y\r\npedia\r\n0\r\n\r\n", out) == 1 && out == "Wikipedia");
    check("unchunk: not yet", docker::unchunk("4\r\nWiki\r\n5\r\nped", out) == 0);
    check("unchunk: broken size", docker::unchunk("zz\r\nWiki\r\n", out) == -1);
    check("unchunk: missing line end", docker::unchunk("4\r\nWikiX\r\n0\r\n\r\n", out) == -1);
    int st = 0;
    std::string body;
    check("http: length", docker::parseHttp("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello", false, st, body) == 1 && st == 200 && body == "hello");
    check("http: length, not yet", docker::parseHttp("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nhello", false, st, body) == 0);
    check("http: length, cut short", docker::parseHttp("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nhello", true, st, body) == -1);
    check("http: no content", docker::parseHttp("HTTP/1.1 204 No Content\r\n\r\n", false, st, body) == 1 && st == 204 && body.empty());
    check("http: until closed", docker::parseHttp("HTTP/1.0 200 OK\r\n\r\nabc", false, st, body) == 0 &&
                                    docker::parseHttp("HTTP/1.0 200 OK\r\n\r\nabc", true, st, body) == 1 && body == "abc");
    check("http: chunked, any case", docker::parseHttp("HTTP/1.1 200 OK\r\ntransfer-ENCODING:  Chunked\r\n\r\n3\r\nabc\r\n0\r\n\r\n", false, st, body) == 1 && body == "abc");
    check("http: not http", docker::parseHttp("SSH-2.0-OpenSSH\r\n\r\n", false, st, body) == -1);
  }

  // ---- where Docker is
  check("endpoint: npipe address", docker::endpointFor(L"npipe:////./pipe/docker_engine") == L"\\\\.\\pipe\\docker_engine");
  check("endpoint: pipe path", docker::endpointFor(L"\\\\.\\pipe\\podman-machine-default") == L"\\\\.\\pipe\\podman-machine-default");
  check("endpoint: tcp", docker::endpointFor(L"tcp://localhost:2375") == L"http://localhost:2375");
  check("endpoint: host and port", docker::endpointFor(L"192.168.1.5:2375/") == L"http://192.168.1.5:2375");
  check("endpoint: nonsense refused", docker::endpointFor(L"docker").empty() && docker::endpointFor(L"npipe:////./pipe/a\\..\\b").empty() &&
                                          docker::endpointFor(L"ssh://me@host").empty() && docker::endpointFor(L"npipe:////server/pipe/x").empty());

  // ---- Docker's list
  std::vector<docker::Container> cs;
  check("list parses", docker::parseList(listJson(), cs));
  check("list keeps the four good ones", cs.size() == 4);
  if (cs.size() == 4) {
    check("name without slash", cs[0].name == L"stack-web-1" && cs[0].running() && !cs[1].running());
    check("compose labels", cs[0].project == L"stack" && cs[0].service == L"web" && cs[2].project.empty());
    check("ports once each, unpublished left out", cs[0].ports == std::vector<int>{8080} && cs[2].ports.empty());
    check("page of a web port", docker::pageOf(cs[0]) == L"http://localhost:8080");
    check("no page for a database", docker::pageOf(cs[1]).empty());
    docker::Container tls;
    tls.ports = {443};
    check("https on 443", docker::pageOf(tls) == L"https://localhost");
    check("display name", docker::displayName(cs[0]) == L"stack-web" && docker::displayName(cs[2]) == L"solo");
    docker::Container n;
    n.name = L"n8n-n8n-1";
    n.project = n.service = L"n8n";
    docker::Container own;
    own.name = L"pgstack-postgres";
    own.project = L"pgstack";
    own.service = L"postgres";
    docker::Container old;
    old.name = L"shop_db_2";
    old.project = L"shop";
    old.service = L"db";
    check("display names Compose made up", docker::displayName(n) == L"n8n" && docker::displayName(own) == L"pgstack-postgres" && docker::displayName(old) == L"shop_db");
    // the page of a project: the service named after it, before the others
    docker::Container gate, ui;
    gate.project = ui.project = ui.service = L"n8n";
    gate.service = L"gotenberg";
    gate.ports = {8154};
    ui.ports = {5678};
    check("a project's page is its namesake's", docker::pageOf(std::vector<const docker::Container*>{&gate, &ui}) == L"http://localhost:5678");
  }
  check("not a list", !docker::parseList("{\"message\":\"x\"}", cs));
  {
    docker::Listing l;
    l.ok = true;
    docker::parseList(listJson(), l.list);
    auto t = docker::targets(l, L"compose:stack");
    check("project targets, oldest first", t.size() == 2 && t[0]->name == L"stack-db-1" && t[1]->name == L"stack-web-1");
    check("target by name, any case", docker::targets(l, L"SOLO").size() == 1 && docker::targets(l, L"nobody").empty());
    auto items = dockerItems(l);
    check("items: the project first", !items.empty() && items[0].project && items[0].target == L"compose:stack" && items[0].running && items[0].page == L"http://localhost:8080");
    check("items: project line", !items.empty() && items[0].sub.find(L"2 containers, 1 running") != std::wstring::npos);
    check("items: five in all", items.size() == 5);
    docker::Listing one = l;
    one.list.resize(3);
    one.list[2].project = L"lonely";  // a project of one container is not listed twice
    check("items: no project of one", dockerItems(one).size() == 4);
    bool shortSha = false;
    for (auto& it : items)
      if (it.target == L"solo") shortSha = it.sub.find(L"sha256:0123456789ab") == 0 && it.sub.find(L"cdef0123") == std::wstring::npos;
    check("items: long image ids are cut", shortSha);
    Pin p = servicePin(items[0]);
    check("pin from an item", p.kind == Pin::Kind::Service && p.service == "docker" && p.target == L"compose:stack" && p.name == L"stack" && !p.id.empty());
  }

  // ---- GitHub
  check("user names", github::validUser(L"octocat") && github::validUser(L"a-b-1") && !github::validUser(L"-a") && !github::validUser(L"a/b") &&
                          !github::validUser(L"") && !github::validUser(std::wstring(40, L'a')));
  check("owner/name", github::validFull(L"octocat/Hello-World") && github::validFull(L"o/repo.name_1") && !github::validFull(L"octocat") &&
                          !github::validFull(L"a/b/c") && !github::validFull(L"a/..") && !github::validFull(L"a/b c") && !github::validFull(L"a/b?x=1"));
  check("tokens", github::validToken("ghp_0123456789abcdefghijABCDEFGHIJ0123") && github::validToken("github_pat_11ABCDEFG0123456789_abcdefghij") &&
                      !github::validToken("short") && !github::validToken("ghp_0123456789abcdefghij\r\nX-Evil: 1"));
  check("addresses", github::urlFor(L"octocat/Hello-World", RepoOpens::Repo) == L"https://github.com/octocat/Hello-World" &&
                         github::urlFor(L"octocat/Hello-World", RepoOpens::Releases) == L"https://github.com/octocat/Hello-World/releases" &&
                         github::urlFor(L"octocat/Hello-World", RepoOpens::Pulls) == L"https://github.com/octocat/Hello-World/pulls" &&
                         github::urlFor(L"evil.com/x", RepoOpens::Repo).empty() && github::urlFor(L"a/b/../../x", RepoOpens::Repo).empty());
  {
    std::vector<github::Repo> rs;
    bool ok = github::parseRepos(
        "[{\"full_name\":\"octocat/Hello-World\",\"description\":null,\"language\":\"C\",\"private\":false,\"fork\":false,\"archived\":false},"
        "{\"full_name\":\"octocat/secret\",\"description\":\" Mine \",\"private\":true,\"fork\":true,\"archived\":true},"
        "{\"full_name\":\"bad name/x\"}]",
        rs);
    check("repos parse, bad names dropped", ok && rs.size() == 2 && rs[1].priv && rs[1].fork && rs[1].archived && rs[1].desc == L"Mine" && rs[0].desc.empty());
    github::Listing l;
    l.ok = true;
    l.list = rs;
    auto items = githubItems(l);
    check("repo items", items.size() == 2 && items[0].name == L"Hello-World" && items[1].sub.find(L"Private") != std::wstring::npos && items[1].priv);
  }

  // ---- secrets
  {
    std::string kept = protectSecret("ghp_0123456789abcdefghijABCDEFGHIJ0123"), back;
    check("secret kept encrypted", kept.rfind("dpapi:", 0) == 0 && kept.find("ghp_") == std::string::npos);
    check("secret reads back", unprotectSecret(kept, back) && back == "ghp_0123456789abcdefghijABCDEFGHIJ0123");
    std::string tampered = kept;
    tampered[tampered.size() / 2] = tampered[tampered.size() / 2] == 'A' ? 'B' : 'A';
    check("tampered secret refused", !unprotectSecret(tampered, back) && back.empty());
    check("plain text is no secret", !unprotectSecret("ghp_0123456789abcdefghijABCDEFGHIJ0123", back));
  }

  // ---- service pins in the settings file
  {
    Config c;
    c.sanitize();
    Pin box;
    box.id = "s1";
    box.kind = Pin::Kind::Service;
    box.service = "docker";
    box.target = L"stack-web-1";
    box.name = L"web";
    box.action = "open";
    Pin repo;
    repo.id = "s2";
    repo.kind = Pin::Kind::Service;
    repo.service = "github";
    repo.target = L"octocat/Hello-World";
    repo.name = L"Hello-World";
    Pin grp;
    grp.id = "g";
    grp.kind = Pin::Kind::Group;
    grp.name = L"Dev";
    grp.children.push_back(repo);
    c.profile().pins = {box, grp};
    c.connectors.docker = c.connectors.github = true;  // every connector starts off
    c.connectors.dockerClick = DockerClick::Restart;
    c.connectors.repoOpens = RepoOpens::Actions;
    c.connectors.dockerHost = L"tcp://localhost:2375";
    c.connectors.githubUser = L"octocat";
    c.connectors.githubToken = protectSecret("ghp_0123456789abcdefghijABCDEFGHIJ0123");
    c.connectors.githubLogin = L"octocat";
    c.connectors.dockerMarks = false;
    check("save", c.save());
    Config d;
    check("load", d.load() == Config::Load::Ok);
    auto& pins = d.profile().pins;
    check("service pin comes back", pins.size() == 2 && pins[0].kind == Pin::Kind::Service && pins[0].service == "docker" && pins[0].target == L"stack-web-1" && pins[0].action == "open");
    check("service pin in a group comes back", pins.size() == 2 && pins[1].children.size() == 1 && pins[1].children[0].service == "github");
    const Connectors& k = d.connectors;
    check("connector settings come back", k.dockerClick == DockerClick::Restart && k.repoOpens == RepoOpens::Actions && k.dockerHost == L"tcp://localhost:2375" &&
                                              k.githubUser == L"octocat" && k.githubToken == c.connectors.githubToken && !k.dockerMarks && k.docker && k.github);
    std::string backup = d.exportText();
    check("a backup has no token", backup.find("dpapi:") == std::string::npos && backup.find("\"token\"") == std::string::npos);
    check("a backup keeps the service pins", backup.find("\"service\":\"docker\"") != std::string::npos || backup.find("\"service\": \"docker\"") != std::string::npos);
    check("reading a backup keeps the token this PC has", d.importText(backup) && d.connectors.githubToken == c.connectors.githubToken);
    check("same container is pinned already", alreadyPinned(pins, box) && !alreadyPinned(pins, Pin{}));
    Pin other = box;
    other.service = "github";
    check("same name, other service is not", !alreadyPinned({box}, other));
    check("click choices", dockerClickFor(pins[0], k) == DockerClick::StartOpen && repoOpensFor(pins[1].children[0], k) == RepoOpens::Actions);
    d.connectors.docker = false;
    check("switched off: hidden", !pinShown(d.connectors, pins[0]) && pinShown(d.connectors, pins[1].children[0]) && pinShown(d.connectors, pins[1]));
    Pin unknown = box;
    unknown.service = "someday";
    check("a service nobody knows stays hidden", !pinShown(d.connectors, unknown));
    check("launchService refuses what is off", !launchService(pins[0], d.connectors));
    check("launchPin leaves service pins alone", (launchPin(pins[0]), true));
    std::string text = pinText(pins[0]);
    Pin back;
    check("pin text round trip", pinParse(text, back) && back.kind == Pin::Kind::Service && back.service == "docker" && back.action == "open");
  }

  // ---- 1.3.0 had Docker and GitHub on from the start: only what was in use stays on
  {
    std::wstring d = dataDir();
    auto load = [&](const std::string& connectors, const std::string& pins) {
      writeFileAtomic(Config::path(), "{\"version\":2,\"firstRun\":false,\"connectors\":" + connectors + ",\"profiles\":[{\"id\":\"m\",\"name\":\"Main\",\"pins\":[" + pins + "]}]}");
      Config c;
      c.load();
      return c;
    };
    std::string dockerPin = "{\"id\":\"d\",\"kind\":\"service\",\"service\":\"docker\",\"name\":\"web\",\"target\":\"web\"}";
    Config a = load("{\"docker\":{\"on\":true},\"github\":{\"on\":true}}", "");
    check("1.3.0's defaults: both off now", !a.connectors.docker && !a.connectors.github);
    Config b = load("{\"docker\":{\"on\":true},\"github\":{\"on\":true,\"user\":\"octocat\"}}", dockerPin);
    check("1.3.0 in use: both stay on", b.connectors.docker && b.connectors.github);
    Config c = load("{\"v\":2,\"docker\":{\"on\":true},\"github\":{\"on\":false}}", "");
    check("1.4.0's own choice stays", c.connectors.docker && !c.connectors.github);
    (void)d;
  }

  // ---- n8n
  {
    std::string json = R"({"data":[
      {"id":"a1","name":"Daily report","active":true,"tags":[{"name":"reports"}],
       "nodes":[{"type":"n8n-nodes-base.webhook","parameters":{"path":"/daily","httpMethod":"POST"}}]},
      {"id":7,"name":"  ","active":false,"nodes":[{"type":"n8n-nodes-base.formTrigger","parameters":{},"webhookId":"f-1"}]},
      {"id":"b2","name":"Off hook","active":true,"nodes":[{"type":"n8n-nodes-base.webhook","disabled":true,"parameters":{"path":"x"}}]},
      {"id":"c3","name":"Param hook","active":true,"nodes":[{"type":"n8n-nodes-base.webhook","parameters":{"path":"user/:id"}}]},
      {"id":"../evil","name":"Bad id","active":true}],
      "nextCursor":"abc=="})";
    std::vector<n8n::Workflow> ws;
    std::string next;
    check("n8n: workflows parse", n8n::parseWorkflows(json, ws, next) && ws.size() == 4 && next == "abc==");
    if (ws.size() == 4) {
      check("n8n: a webhook and its method", ws[0].trigger == L"webhook" && ws[0].path == L"daily" && ws[0].method == L"POST" && ws[0].tags.size() == 1);
      check("n8n: a form, numbers as ids, a name for none", ws[1].trigger == L"form" && ws[1].path == L"f-1" && ws[1].id == "7" && ws[1].name == L"Workflow 7");
      check("n8n: a switched-off node and :parameters start nothing", ws[2].trigger.empty() && ws[3].trigger.empty());
      check("n8n: addresses", n8n::startUrl(L"http://localhost:5678/", ws[0]) == L"http://localhost:5678/webhook/daily" &&
                                  n8n::startUrl(L"http://localhost:5678", ws[1]) == L"http://localhost:5678/form/f-1" && n8n::startUrl(L"http://x", ws[2]).empty() &&
                                  n8n::editorUrl(L"http://localhost:5678/", "a1") == L"http://localhost:5678/workflow/a1" &&
                                  n8n::runsUrl(L"https://n8n.example.org", "a1") == L"https://n8n.example.org/workflow/a1/executions");
    }
    check("n8n: last runs", n8n::parseLastRun(R"({"data":[{"status":"error"}]})") == L"error" && n8n::parseLastRun(R"({"data":[{"finished":true}]})") == L"success" &&
                                n8n::parseLastRun(R"({"data":[{"finished":false,"stoppedAt":"2026"}]})") == L"error" && n8n::parseLastRun(R"({"data":[]})").empty());
    check("n8n: what may be asked", n8n::validBase(L"http://localhost:5678") && n8n::validBase(L"https://n8n.example.org/") && !n8n::validBase(L"localhost:5678") &&
                                        !n8n::validBase(L"file://c:/x") && n8n::validId("aZ09_-") && !n8n::validId("a/b") && !n8n::validId("") &&
                                        n8n::validKey("eyJhbGciOiJIUzI1NiJ9.abc") && !n8n::validKey("short") && !n8n::validKey("has a space in it"));
    ServiceStates s;
    s.n8n = true;
    s.flows.ok = true;
    s.flows.list = ws;
    s.lastRuns["a1"] = L"error";
    Pin p;
    p.kind = Pin::Kind::Service;
    p.service = "n8n";
    p.target = L"a1";
    Connectors k;
    k.n8n = true;
    PinState st = serviceState(p, s, k);
    check("n8n: a failed last run turns the mark red", st.known && st.on && st.alert && st.sub == L"Active \x00B7 last run failed");
    s.lastRuns["a1"] = L"success";
    check("n8n: a good one does not", !serviceState(p, s, k).alert);
    p.target = L"gone";
    check("n8n: a deleted workflow says so", serviceState(p, s, k).sub == L"Not found in n8n");
  }

  // ---- games, from what launchers keep on disk
  {
    std::string vdf = "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n\t\t\"apps\" { \"10\" \"1\" }\n\t}\n"
                      "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t}\n}\n";
    auto libs = games::steamLibraries(vdf);
    check("steam: libraries", libs.size() == 2 && libs[0] == L"C:\\Program Files (x86)\\Steam" && libs[1] == L"D:\\SteamLibrary");
    check("steam: the old way of listing them", games::steamLibraries("\"LibraryFolders\" { \"TimeNextStatsReport\" \"1\" \"1\" \"E:\\\\Games\" }") == std::vector<std::wstring>{L"E:\\Games"});
    games::Game g;
    check("steam: an installed game", games::steamGame("\"AppState\"\n{\n\"appid\" \"620\"\n\"name\" \"Portal 2\"\n\"StateFlags\" \"4\"\n}", g) && g.key == L"steam:620" && g.name == L"Portal 2");
    check("steam: half downloaded, or a tool, is no game", !games::steamGame("\"AppState\" { \"appid\" \"1\" \"name\" \"X\" \"StateFlags\" \"1026\" }", g) &&
                                                               !games::steamGame("\"AppState\" { \"appid\" \"228980\" \"name\" \"Steamworks Common Redistributables\" \"StateFlags\" \"4\" }", g));
    check("steam: broken files", !games::steamGame("\"AppState\" { \"appid\" ", g) && !games::steamGame("", g));
    check("epic: a game", games::epicGame(R"({"DisplayName":"Tidal Racers","AppName":"Tidal","CatalogNamespace":"ns1","CatalogItemId":"item2","AppCategories":["public","games"]})", g) &&
                              g.key == L"epic:ns1:item2:Tidal" && g.launcher == L"Epic Games");
    check("epic: engines and half installs are not", !games::epicGame(R"({"DisplayName":"Engine","AppName":"UE","CatalogNamespace":"a","CatalogItemId":"b","AppCategories":["engines"]})", g) &&
                                                         !games::epicGame(R"({"DisplayName":"X","AppName":"x","CatalogNamespace":"a","CatalogItemId":"b","bIsIncompleteInstall":true})", g) &&
                                                         !games::epicGame(R"({"DisplayName":"X","AppName":"x/../y","CatalogNamespace":"a","CatalogItemId":"b"})", g));
    // a whole Steam on disk, with a cover where newer Steams keep it
    std::wstring steam = joinPath(dataDir(), L"FakeSteam");
    SHCreateDirectoryExW(nullptr, joinPath(steam, L"steamapps").c_str(), nullptr);
    SHCreateDirectoryExW(nullptr, joinPath(steam, L"appcache\\librarycache\\620\\abc123").c_str(), nullptr);
    writeFileAtomic(joinPath(steam, L"steamapps\\libraryfolders.vdf"), "\"libraryfolders\" { }");
    writeFileAtomic(joinPath(steam, L"steamapps\\appmanifest_620.acf"), "\"AppState\" { \"appid\" \"620\" \"name\" \"Portal 2\" \"StateFlags\" \"4\" }");
    writeFileAtomic(joinPath(steam, L"steamapps\\appmanifest_70.acf"), "\"AppState\" { \"appid\" \"70\" \"name\" \"Half-Life\" \"StateFlags\" \"6\" }");
    writeFileAtomic(joinPath(steam, L"appcache\\librarycache\\620\\abc123\\library_600x900.jpg"), "jpg");
    auto found = games::steamGames(steam);
    std::sort(found.begin(), found.end(), [](const games::Game& x, const games::Game& y) { return x.name < y.name; });
    check("steam: games from disk", found.size() == 2 && found[0].name == L"Half-Life" && found[1].key == L"steam:620");
    check("steam: the cover the library shows", found.size() == 2 && found[1].picture.find(L"abc123\\library_600x900.jpg") != std::wstring::npos && found[0].picture.empty());
    std::wstring epic = joinPath(dataDir(), L"FakeEpic");
    SHCreateDirectoryExW(nullptr, epic.c_str(), nullptr);
    writeFileAtomic(joinPath(epic, L"A.item"), R"({"DisplayName":"Tidal Racers","AppName":"Tidal","CatalogNamespace":"ns1","CatalogItemId":"item2","AppCategories":["games"]})");
    writeFileAtomic(joinPath(epic, L"B.item"), "not json");
    check("epic: games from disk", games::epicGames(epic).size() == 1);
    auto refused = [](const wchar_t* key) {  // only keys that cannot be launched: nothing starts
      std::wstring e;
      return !games::launch(key, e);
    };
    check("games: launching checks what it is given", refused(L"steam:12x") && refused(L"epic:a:b") && refused(L"gog:../1") && refused(L"other:1"));
  }

  // ---- project folders
  {
    std::wstring root = joinPath(dataDir(), L"Projects");
    for (const wchar_t* f : {L"alpha\\.git", L"beta", L"beta\\res", L".hidden-tool", L"node_modules", L"gamma"}) SHCreateDirectoryExW(nullptr, joinPath(root, f).c_str(), nullptr);
    writeFileAtomic(joinPath(root, L"beta\\res\\app.ico"), "ico");
    writeFileAtomic(joinPath(root, L"loose.txt"), "a file, no folder");
    std::wstring err;
    auto l = folders::list({root, joinPath(dataDir(), L"Nowhere")}, err);
    check("folders: the folders inside, by name", l.size() == 3 && l[0].name == L"alpha" && l[1].name == L"beta" && l[2].name == L"gamma" && err.empty());
    check("folders: Git is noticed", l.size() == 3 && l[0].git && !l[1].git);
    check("folders: a project's own icon", folders::projectPicture(joinPath(root, L"beta")) == joinPath(root, L"beta\\res\\app.ico") && folders::projectPicture(joinPath(root, L"gamma")).empty());
    folders::list({}, err);
    check("folders: none chosen says so", !err.empty());
    err.clear();
    folders::list({joinPath(dataDir(), L"Nowhere")}, err);
    check("folders: gone says so", !err.empty());
    auto items = folderItems(l);
    check("folders: items", items.size() == 3 && items[0].target == joinPath(root, L"alpha") && items[0].sub == L"Projects \x00B7 Git");
    std::wstring e2;
    check("folders: opening one that is gone", !folders::open(joinPath(root, L"gone"), FolderOpens::Explorer, e2) && !e2.empty());
  }

  // ---- sound outputs: only asked, never changed (switching would change what the person hears)
  {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstring err;
    auto outs = sound::outputs(err);
    int current = 0;
    for (auto& o : outs) current += o.current;
    printf("     (%zu sound outputs here)\n", outs.size());
    check("sound: listed, one of them in use", outs.empty() ? !err.empty() : current == 1);
    std::vector<sound::Device> three = {{L"a", L"A", L"", false}, {L"b", L"B", L"", true}, {L"c", L"C", L"", false}};
    check("sound: the next one", sound::after(three) == L"c");
    three[2].current = true;
    three[1].current = false;
    check("sound: round again", sound::after(three) == L"a");
    auto items = soundItems(three);
    check("sound: Next output first", items.size() == 4 && items[0].target == L"next" && items[3].running);
    CoUninitialize();
  }

  // ---- against the stand-in engine
  Engine e;
  e.pipe = L"\\\\.\\pipe\\rt_test_docker_" + std::to_wstring(GetCurrentProcessId());
  HANDLE th = CreateThread(nullptr, 0, engineThread, &e, 0, nullptr);
  check("stand-in engine runs", WaitForSingleObject(e.ready, 3000) == WAIT_OBJECT_0);
  std::wstring host = L"npipe:////./pipe/rt_test_docker_" + std::to_wstring(GetCurrentProcessId());
  {
    double t0 = nowSec();
    docker::Listing l = docker::list(host);
    check("list over the pipe", l.ok && l.list.size() == 4);
    printf("     (%.1f ms)\n", (nowSec() - t0) * 1000);
    check("asked for every container", !e.requests().empty() && e.requests().back().rfind("GET /containers/json?all=1 HTTP/1.1", 0) == 0);
    std::wstring err;
    e.forget();
    check("start", docker::act(host, kDb, "start", err) && e.requests().size() == 1 && e.requests()[0] == std::string("POST /containers/") + kDb + "/start HTTP/1.1");
    e.forget();
    check("stop waits ten seconds at most", docker::act(host, kWeb, "stop", err) && e.requests().size() == 1 && e.requests()[0] == std::string("POST /containers/") + kWeb + "/stop?t=10 HTTP/1.1");
    check("Docker's own words on failure", !docker::act(host, kBroken, "start", err) && err.find(L"driver failed") != std::wstring::npos);
    e.forget();
    check("no made-up verbs", !docker::act(host, kDb, "kill", err) && !docker::act(host, "../../x", "start", err) && e.requests().empty());
  }
  {
    docker::Listing none = docker::list(L"npipe:////./pipe/rt_test_nobody_here");
    check("no engine: plain words", !none.ok && none.err == L"Docker is not running.");
    docker::Listing junk = docker::list(L"docker");
    check("unusable address", !junk.ok && !junk.err.empty());
  }
  {  // clicks, as on the wheel
    WNDCLASSW wc{};
    wc.lpfnWndProc = noteProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"rt_test_notes";
    RegisterClassW(&wc);
    HWND w = CreateWindowW(L"rt_test_notes", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    serviceReplyTo(w, WM_APP + 5);
    Connectors k;
    check("connectors start off", !k.docker && !k.github && !k.folders && !k.games && !k.sound && !k.n8n);
    k.docker = true;
    k.dockerHost = host;
    k.dockerLaunch = false;  // never start the real Docker Desktop from a test
    Pin p;
    p.kind = Pin::Kind::Service;
    p.service = "docker";
    p.name = L"stack";
    p.target = L"compose:stack";
    e.forget();
    check("a click on a project", launchService(p, k));
    check("  is answered", waitNote(1, 8000));
    auto rq = e.requests();
    // web runs, db does not: "start or stop" stops what runs
    check("  stops what runs", rq.size() == 2 && rq[1] == std::string("POST /containers/") + kWeb + "/stop?t=10 HTTP/1.1");
    check("  and says so", !g_notes.empty() && g_notes.back().text == L"Stopped." && !g_notes.back().error && g_notes.back().title == L"stack");
    p.target = L"solo";
    p.name = L"solo";
    p.action = "start";
    e.forget();
    launchService(p, k);
    check("start a stopped one", waitNote(2, 8000) && e.requests().size() == 2 && e.requests()[1] == std::string("POST /containers/") + kSolo + "/start HTTP/1.1");
    p.target = L"stack-web-1";
    p.action.clear();
    k.dockerClick = DockerClick::Start;
    e.forget();
    launchService(p, k);
    check("start one that runs: nothing to do", waitNote(3, 8000) && e.requests().size() == 1 && g_notes.back().text == L"It was running already.");
    p.target = L"nobody";
    launchService(p, k);
    check("a container that is gone", waitNote(4, 8000) && g_notes.back().error && g_notes.back().text.find(L"no container called nobody") != std::wstring::npos);
    p.target = L"broken";
    p.action = "restart";
    launchService(p, k);
    check("Docker refuses: its words reach the note", waitNote(5, 8000) && g_notes.back().error && g_notes.back().text.find(L"driver failed") != std::wstring::npos);
    Connectors gone = k;
    gone.dockerHost = L"npipe:////./pipe/rt_test_nobody_here";
    launchService(p, gone);
    check("no Docker: said plainly", waitNote(6, 8000) && g_notes.back().error && g_notes.back().text == L"Docker is not running.");
    // states for the wheel
    Pin onWheel;
    onWheel.kind = Pin::Kind::Service;
    onWheel.service = "docker";
    onWheel.target = L"stack-web-1";
    check("only asked with its pins on the wheel", !wantsStates(k, {}) && wantsStates(k, {onWheel}));
    askStates(k, {onWheel}, w, WM_APP + 6);
    ServiceStates* got = nullptr;
    for (DWORD t = GetTickCount(); !got && GetTickCount() - t < 5000;) {
      MSG msg;
      if (PeekMessageW(&msg, w, WM_APP + 6, WM_APP + 6, PM_REMOVE)) got = (ServiceStates*)msg.lParam;
      else Sleep(10);
    }
    check("what runs, for the wheel", got && got->docker && !got->sound && !got->n8n && got->containers.ok && got->containers.list.size() == 4);
    if (got) {
      k.dockerClick = DockerClick::Toggle;
      PinState st = serviceState(onWheel, *got, k);
      check("  as the wheel shows it", st.known && st.on && !st.alert && st.sub == L"Running \x00B7 click to stop");
      k.dockerClick = DockerClick::StartOpen;
      check("  what a click would do", serviceState(onWheel, *got, k).sub == L"Running \x00B7 click to open");
    }
    delete got;
    serviceReplyTo(nullptr, 0);
    DestroyWindow(w);
  }
  e.quit = true;
  HANDLE poke = CreateFileW(e.pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);  // wakes the engine to see it is over
  if (poke != INVALID_HANDLE_VALUE) CloseHandle(poke);
  WaitForSingleObject(th, 3000);

  printf("%s: %d failed\n", bad ? "FAILED" : "PASSED", bad);
  return bad ? 1 : 0;
}
