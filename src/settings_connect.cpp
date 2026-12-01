// Settings: the Connectors page, and what the connectors offer on the Pins page (the "..." beside Taskbar).
#include <process.h>

#include <cwctype>

#include "app.h"
#include "picture.h"
#include "settings.h"

namespace rt {

namespace {
const Color kGood = Color::hex(0x35C27A);
const wchar_t* const kAppsGlyph = L"\xF0E2";

struct SourceAsk {
  int source = 0;
  uint32_t serial = 0;
  HWND notify = nullptr;
  Connectors cfg;      // what the question needs, without any secret
  std::string token;   // the GitHub token or the n8n key, only for this question, wiped afterwards
  int check = 0;       // 1: a GitHub token to try before it is kept, 2: an n8n key
};

struct SourceAnswer {
  int source = 0;
  uint32_t serial = 0;
  int check = 0;
  bool ok = false;
  std::wstring err, login;
  std::vector<ServiceItem> items;
  int running = 0, total = 0;
  std::string kept;    // the token or key that works, encrypted
};

void wipe(std::string& s) {
  if (!s.empty()) SecureZeroMemory(s.data(), s.size());
  s.clear();
}
void wipe(std::wstring& s) {
  if (!s.empty()) SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t));
  s.clear();
}

unsigned __stdcall sourceThread(void* p) {
  std::unique_ptr<SourceAsk> a((SourceAsk*)p);
  auto* r = new SourceAnswer;
  r->source = a->source;
  r->serial = a->serial;
  r->check = a->check;
  std::wstring err;
  if (a->check == 1) {
    r->ok = github::whoAmI(a->token, r->login, r->err);
  } else if (a->check == 2) {
    r->ok = n8n::check(a->cfg.n8nUrl, a->token, r->err);
  } else {
    switch (SettingsWindow::svcOf(a->source)) {
      case Svc::Docker: {
        docker::Listing l = docker::list(a->cfg.dockerHost);
        r->ok = l.ok;
        r->err = l.err;
        r->total = (int)l.list.size();
        for (auto& c : l.list) r->running += c.running();
        r->items = dockerItems(l);
        break;
      }
      case Svc::Github: {
        github::Listing l = github::list(a->token, trim(a->cfg.githubUser));
        r->ok = l.ok;
        r->err = l.err;
        r->login = l.login;
        r->total = (int)l.list.size();
        r->items = githubItems(l);
        break;
      }
      case Svc::Folders: {
        auto l = folders::list(a->cfg.folderRoots, err);
        r->ok = err.empty() || !l.empty();
        r->err = err;
        r->total = (int)l.size();
        r->items = folderItems(l);
        break;
      }
      case Svc::Games: {
        auto l = games::list(a->cfg, err);
        r->ok = !l.empty();
        r->err = err;
        r->total = (int)l.size();
        r->items = gameItems(l);
        break;
      }
      case Svc::Sound: {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto l = sound::outputs(err);
        CoUninitialize();
        r->ok = !l.empty();
        r->err = err;
        r->total = (int)l.size();
        for (auto& d : l)
          if (d.current) r->login = d.name;  // the one in use, for the status line
        r->items = soundItems(l);
        break;
      }
      case Svc::N8n: {
        n8n::Listing l = n8n::list(a->cfg.n8nUrl, a->token);
        r->ok = l.ok;
        r->err = l.err;
        r->total = (int)l.list.size();
        for (auto& w : l.list) r->running += w.active;
        r->items = n8nItems(l, a->cfg.n8nUrl);
        break;
      }
      default: break;
    }
  }
  if (a->check && r->ok && (r->kept = protectSecret(a->token)).empty()) {
    r->ok = false;
    r->err = L"Windows could not keep it safe, so it was not saved.";
  }
  wipe(a->token);
  if (!PostMessageW(a->notify, SettingsWindow::kSourceMsg, 0, (LPARAM)r)) delete r;
  return 0;
}

bool startAsk(SourceAsk* a) {
  uintptr_t t = _beginthreadex(nullptr, 0, sourceThread, a, 0, nullptr);
  if (t) {
    CloseHandle((HANDLE)t);
    return true;
  }
  wipe(a->token);
  delete a;
  return false;
}

bool fits(const std::wstring& hay, const std::wstring& want) {  // every word somewhere
  for (size_t i = 0; i < want.size();) {
    size_t e = std::min(want.find(L' ', i), want.size());
    if (e > i && hay.find(want.substr(i, e - i)) == std::wstring::npos) return false;
    i = e + 1;
  }
  return true;
}

std::wstring lowerFirst(std::wstring s) {
  if (!s.empty()) s[0] = (wchar_t)towlower(s[0]);
  return s;
}

std::wstring count(int n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); }
}  // namespace

// ---------------------------------------------------------------- asking
void SettingsWindow::loadSource(int s, bool again) {
  if (s <= kSrcApps || s >= kSrcCount || headless_) return;
  SourceData& d = src_[s];
  if (d.busy || (d.done && !again)) return;
  Connectors& k = app_.cfg.connectors;
  auto* a = new SourceAsk;
  a->source = s;
  a->notify = hwnd_;
  a->cfg = k;
  a->cfg.githubToken.clear();  // the thread gets only the one secret it needs, as plain text in `token`
  a->cfg.n8nKey.clear();
  std::wstring why;
  switch (svcOf(s)) {
    case Svc::Github:
      if (!k.githubToken.empty() && !unprotectSecret(k.githubToken, a->token)) why = L"The saved token cannot be read by this Windows account. Add it again in Connectors.";
      else if (a->token.empty() && trim(k.githubUser).empty()) why = L"Add your GitHub user name or a token in Connectors first.";
      break;
    case Svc::N8n:
      if (k.n8nKey.empty()) why = L"Add an n8n API key in Connectors first.";
      else if (!unprotectSecret(k.n8nKey, a->token)) why = L"The saved n8n key cannot be read by this Windows account. Add it again in Connectors.";
      break;
    case Svc::Folders:
      if (k.folderRoots.empty()) why = L"Choose the folder your projects are in, under Connectors > Project folders.";
      break;
    default: break;
  }
  if (!why.empty()) {
    wipe(a->token);
    delete a;
    d.serial++;  // whatever is still on its way is old now
    d.busy = d.ok = false;
    d.done = true;
    d.err = why;
    d.items.clear();
    d.total = d.running = 0;
    return;
  }
  a->serial = ++d.serial;
  d.busy = true;
  if (!startAsk(a)) d.busy = false;
}

void SettingsWindow::sourceArrived(void* p) {
  std::unique_ptr<SourceAnswer> r((SourceAnswer*)p);
  invalidate();
  Connectors& k = app_.cfg.connectors;
  if (r->check == 1) {  // a GitHub token
    if (r->serial != tokenSerial_) return;
    tokenBusy_ = false;
    if (!r->ok) {
      tokenErr_ = r->err;
      return;
    }
    k.githubToken = r->kept;
    k.githubLogin = r->login;
    tokenErr_.clear();
    wipe(tokenBuf_);
    changed();
    say(L"GitHub knows you as " + r->login);
    src_[kSrcGithub].busy = false;
    loadSource(kSrcGithub, true);
    return;
  }
  if (r->check == 2) {  // an n8n key
    if (r->serial != n8nKeySerial_) return;
    n8nKeyBusy_ = false;
    if (!r->ok) {
      n8nKeyErr_ = r->err;
      return;
    }
    k.n8nKey = r->kept;
    n8nKeyErr_.clear();
    wipe(n8nKeyBuf_);
    changed();
    say(L"n8n accepted the key");
    src_[kSrcN8n].busy = false;
    loadSource(kSrcN8n, true);
    return;
  }
  if (r->source <= kSrcApps || r->source >= kSrcCount) return;
  SourceData& d = src_[r->source];
  if (r->serial != d.serial) return;  // asked again since
  d.busy = false;
  d.done = true;
  d.ok = r->ok;
  d.err = r->err;
  d.login = r->login;
  d.total = r->total;
  d.running = r->running;
  d.items = std::move(r->items);
  // An account can be renamed on GitHub: the page says who the token belongs to now.
  if (r->source == kSrcGithub && r->ok && !k.githubToken.empty() && !r->login.empty() && r->login != k.githubLogin) {
    k.githubLogin = r->login;
    changed();
  }
}

void SettingsWindow::saveToken() {
  std::string t = narrow(trim(tokenBuf_));
  if (!github::validToken(t)) {
    wipe(t);
    tokenErr_ = L"That does not look like a GitHub token. Copy it again from GitHub.";
    return;
  }
  auto* a = new SourceAsk;
  a->check = 1;
  a->notify = hwnd_;
  a->serial = ++tokenSerial_;
  a->token = std::move(t);
  tokenBusy_ = true;
  tokenErr_.clear();
  if (!startAsk(a)) {
    tokenBusy_ = false;
    tokenErr_ = L"Could not start asking GitHub.";
  }
}

void SettingsWindow::saveN8nKey() {
  std::string t = narrow(trim(n8nKeyBuf_));
  if (!n8n::validKey(t)) {
    wipe(t);
    n8nKeyErr_ = L"That does not look like an n8n API key. Copy it again from n8n.";
    return;
  }
  auto* a = new SourceAsk;
  a->check = 2;
  a->notify = hwnd_;
  a->serial = ++n8nKeySerial_;
  a->cfg.n8nUrl = app_.cfg.connectors.n8nUrl;
  a->token = std::move(t);
  n8nKeyBusy_ = true;
  n8nKeyErr_.clear();
  if (!startAsk(a)) {
    n8nKeyBusy_ = false;
    n8nKeyErr_ = L"Could not start asking n8n.";
  }
}

void SettingsWindow::sourceStatus(int s, std::wstring& line, bool& good) {
  const SourceData& d = src_[s];
  Connectors& k = app_.cfg.connectors;
  Svc v = svcOf(s);
  good = false;
  if (!serviceOn(k, v)) {
    line = L"Off: its pins stay in your list but leave the wheel";
    return;
  }
  if (d.busy && !d.done) {
    line = L"Asking " + std::wstring(serviceInfo(v).title) + L"...";
    return;
  }
  if (!d.done) {
    line.clear();
    return;
  }
  if (!d.ok) {
    bool bare = (v == Svc::Github && k.githubToken.empty() && trim(k.githubUser).empty()) || (v == Svc::N8n && k.n8nKey.empty()) || (v == Svc::Folders && k.folderRoots.empty());
    line = !bare ? d.err : v == Svc::Github ? L"Not set up yet: add a token or a user name below" : v == Svc::N8n ? L"Not set up yet: add its API key below" : L"Not set up yet: choose your projects folder below";
    return;
  }
  good = true;
  switch (v) {
    case Svc::Docker:
      line = d.total ? L"Docker answers: " + count(d.total, L"container", L"containers") + L", " + std::to_wstring(d.running) + L" running" : L"Docker answers. It has no containers yet";
      break;
    case Svc::Github: line = count(d.total, L"repository", L"repositories") + L" of " + d.login + (k.githubToken.empty() ? L", public ones only" : L""); break;
    case Svc::Folders: line = count(d.total, L"project folder", L"project folders"); break;
    case Svc::Games: line = count(d.total, L"game", L"games") + L" found"; break;
    case Svc::Sound: line = count(d.total, L"output", L"outputs") + (d.login.empty() ? std::wstring() : L", " + d.login + L" in use"); break;
    case Svc::N8n: line = L"n8n answers: " + count(d.total, L"workflow", L"workflows") + L", " + std::to_wstring(d.running) + L" active"; break;
    default: line.clear();
  }
}

bool SettingsWindow::boxDone(uint32_t id, bool enter) {
  bool now = ui.focused(id);
  bool& was = boxFocus_[id];
  bool left = was && !now;
  was = now;
  return enter || left;
}

// ---------------------------------------------------------------- folding sections
void SettingsWindow::foldAll(bool fold) {
  for (int i = 0; i < kSvcCount; i++) folded_[serviceInfo((Svc)i).id] = fold;
}

void SettingsWindow::foldAllButton(RectF r) {
  bool open = false;
  for (int i = 0; i < kSvcCount; i++) open |= !folded_[serviceInfo((Svc)i).id];
  if (ui.button(ui.id("foldall"), r, open ? L"Collapse all" : L"Expand all", Btn::Standard, open ? L"\xE70E" : L"\xE70D")) foldAll(open);
}

// The head of a section: click it to fold the section away, the switch turns the service on or off. True: draw its
// insides now, then endFold().
bool SettingsWindow::foldCard(const char* key, int source, const wchar_t* glyph, const wchar_t* title, const std::wstring& status, bool& on) {
  bool open = !folded_[key];
  RectF h = RectF::xywh(c_.x, c_.y, c_.w, 62);
  c_.y += 66;
  RectF sw(h.r - 70, h.t, h.r - 14, h.b), again(sw.l - 40, h.cy() - 16, sw.l - 8, h.cy() + 16);
  uint32_t id = ui.id(key, 0xF01D);
  bool overSwitch = ui.hot(sw) || (on && ui.hot(again));
  if (!overSwitch && ui.press(id, h)) {
    open = !open;
    folded_[key] = !open;
  }
  bool hv = ui.hot(h) && !overSwitch;
  if (hv) ui.cursor = LoadCursorW(nullptr, IDC_HAND);
  float a = ui.anim(id, hv ? 1.f : 0.f);
  ui.p->rrect(h, 10, mix(ui.pal.card, ui.pal.cardHover, a));
  ui.p->rrectStroke(h.inset(0.5f), 10, ui.pal.stroke, 1);
  ui.glyph(RectF::xywh(h.l + 8, h.t, 24, h.h()), open ? L"\xE70D" : L"\xE76C", 11.f, ui.pal.dim);
  RectF ic = RectF::xywh(h.l + 38, h.cy() - 18, 36, 36);
  ui.p->rrect(ic, 9, ui.pal.accent.withA(on ? 0.15f : 0.06f));
  ui.glyph(ic, glyph, 18.f, on ? ui.pal.accent : ui.pal.faint);
  ui.text(RectF(ic.r + 12, h.t + 9, again.l - 6, h.t + 32), title, 14.5f, ui.pal.text, 600);
  ui.text(RectF(ic.r + 12, h.t + 32, again.l - 6, h.b - 8), status, 12.f, ui.pal.dim);
  if (on && src_[source].busy) {
    spinner(again.center(), 7);
  } else if (on && ui.iconButton(ui.id(key, 0xF03), again, L"\xE72C", L"Ask again", true, 12.f)) {
    src_[source].busy = false;
    loadSource(source, true);
  }
  if (ui.toggle(ui.id(key, 0xF02), sw, on)) {
    changed(true);
    if (on) {
      src_[source].busy = false;
      src_[source].done = false;  // asked when the page draws it next
    } else if (source_ == source) {
      source_ = kSrcApps;
    }
  }
  ui.tooltip(sw, on ? L"On. Switched off, its pins leave the wheel and nothing is asked of it" : L"Off. Its pins are kept, and come back when it is on");
  float k = ui.anim(id ^ 0x5EC7u, open ? 1.f : 0.f, 16.f);
  if (k <= 0.001f) return false;
  float bh = foldH_[key];
  fold_ = {key, c_.y, c_.x, c_.w, bh * k, bh > 0 && k < 0.999f};
  if (fold_.clipped) ui.pushClip(RectF(c_.x - 2, c_.y, c_.x + c_.w + 2, c_.y + fold_.shown));
  c_.x += 24;
  c_.w -= 24;
  return true;
}

void SettingsWindow::endFold() {
  float h = c_.y - fold_.top;
  foldH_[fold_.key] = h;
  c_.x = fold_.x;
  c_.w = fold_.w;
  if (fold_.clipped) ui.popClip();
  float shown = fold_.clipped ? fold_.shown : h;
  if (shown > 12) ui.p->rrect(RectF(c_.x + 11, fold_.top, c_.x + 13, fold_.top + shown - 10), 1, ui.pal.strokeStrong.alpha(0.6f));  // ties the rows to their head
  c_.y = fold_.top + shown + 8;
}

// ---------------------------------------------------------------- the page
void SettingsWindow::pageConnectors(RectF) {
  Connectors& k = app_.cfg.connectors;
  c_.y += 6;
  using Body = void (SettingsWindow::*)();
  static const Body bodies[kSvcCount] = {&SettingsWindow::dockerBody, &SettingsWindow::githubBody, &SettingsWindow::foldersBody,
                                         &SettingsWindow::gamesBody, &SettingsWindow::soundBody, &SettingsWindow::n8nBody};
  for (int i = 0; i < kSvcCount; i++) {
    Svc v = (Svc)i;
    const ServiceInfo& info = serviceInfo(v);
    int s = 1 + i;
    if (serviceOn(k, v)) loadSource(s);
    std::wstring line;
    bool good = false;
    sourceStatus(s, line, good);
    if (foldCard(info.id, s, info.glyph, info.title, line, serviceSwitch(k, v))) {
      (this->*bodies[i])();
      endFold();
    }
  }
  c_.y += 4;
  ui.text(RectF::xywh(c_.x + 2, c_.y, c_.w, 20), L"Every connector is off until you turn it on. Add what they offer on the Pins page, with the \x2026 button beside Taskbar.", 12.5f, ui.pal.dim);
  c_.y += 24;
}

void SettingsWindow::dockerBody() {
  Connectors& k = app_.cfg.connectors;
  SourceData& d = src_[kSrcDocker];
  segRow("dkclick", L"A click on a container", L"On the wheel. Right-click it there for the rest", k.dockerClick, {L"Start or stop", L"Start and open", L"Start", L"Restart"}, 420);
  toggleRow("dklaunch", L"Start Docker Desktop when it is not running", L"The click waits until Docker is ready", k.dockerLaunch);
  toggleRow("dkmarks", L"Mark running containers on the wheel", L"Like running apps. Docker is asked each time the wheel opens", k.dockerMarks);
  toggleRow("dktell", L"Tell me when it is done", L"A note from the tray icon once a container has started or stopped", k.dockerTell);
  {
    uint32_t id = ui.id("dkhost");
    if (!ui.focused(id)) hostBuf_ = k.dockerHost;
    bool enter = false;
    RectF r = row(L"Docker address", L"Empty finds Docker Desktop. Another engine: tcp://localhost:2375", clampf(c_.w * 0.4f, 190.f, 290.f), 60);
    ui.textBox(id, r, hostBuf_, L"Docker Desktop", nullptr, &enter);
    if (boxDone(id, enter)) {
      std::wstring v = trim(hostBuf_);
      if (v != k.dockerHost) {
        if (!v.empty() && docker::endpointFor(v).empty()) {
          say(L"That address cannot be used. Try tcp://host:port");
        } else {
          k.dockerHost = v;
          changed();
          d.busy = false;
          loadSource(kSrcDocker, true);
        }
      }
      if (enter) ui.clearFocus();
    }
  }
  // Only when Docker does not answer: the way to get it going. Otherwise the head says how it stands.
  std::wstring exe = docker::desktopExe();
  if (k.docker && d.done && !d.ok && !exe.empty()) {
    RectF b = row(L"Docker Desktop is not answering", L"Start it, then ask again with the arrow above", 196);
    if (ui.button(ui.id("dkstart"), b, L"Start Docker Desktop", Btn::Accent, L"\xE768")) {
      ShellExecuteW(hwnd_, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      say(L"Docker Desktop is starting. Ask again in a minute");
    }
  }
}

void SettingsWindow::githubBody() {
  Connectors& k = app_.cfg.connectors;
  SourceData& d = src_[kSrcGithub];
  if (!k.githubToken.empty()) {
    std::wstring desc = L"As " + (k.githubLogin.empty() ? std::wstring(L"your account") : k.githubLogin) +
                        L", private repositories included. The token is kept encrypted for your Windows account";
    RectF b = row(L"Signed in with a token", desc.c_str(), 118, 64);
    if (ui.button(ui.id("ghout"), b, L"Remove", Btn::Standard, L"\xE74D")) {
      k.githubToken.clear();
      k.githubLogin.clear();
      changed();
      d.busy = false;
      loadSource(kSrcGithub, true);
      say(L"The token is gone from this PC");
    }
  } else {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 146);
    c_.y += 150;
    ui.card(r, 8);
    ui.text(RectF(r.l + 16, r.t + 9, r.r - 12, r.t + 31), L"A token from GitHub", 13.5f, ui.pal.text);
    ui.text(RectF(r.l + 16, r.t + 30, r.r - 12, r.t + 50), L"Lists your private repositories too. Reading their metadata is all it needs.", 12.f, ui.pal.dim);
    bool enter = false;
    float bw = 86, mw = clampf(r.w() * 0.26f, 120.f, 150.f);
    RectF box(r.l + 14, r.t + 58, r.r - 14 - mw - 8 - bw - 8, r.t + 92);
    ui.textBox(ui.id("ghtoken"), box, tokenBuf_, L"Paste it here", L"\xE8D7", &enter, true);
    bool can = !trim(tokenBuf_).empty() && !tokenBusy_;
    if (ui.button(ui.id("ghsave"), RectF(box.r + 8, box.t, box.r + 8 + bw, box.b), tokenBusy_ ? L"Asking" : L"Save", Btn::Accent, nullptr, can) || (enter && can)) saveToken();
    RectF mk(r.r - 14 - mw, box.t, r.r - 14, box.b);
    ui.tooltip(mk, L"Opens GitHub in your browser. Give it read access to all your repositories, then copy it here");
    if (ui.button(ui.id("ghmake"), mk, L"Make one", Btn::Standard, L"\xE8A7"))
      ShellExecuteW(hwnd_, L"open", L"https://github.com/settings/personal-access-tokens/new", nullptr, nullptr, SW_SHOWNORMAL);
    bool bad = !tokenErr_.empty() && !tokenBusy_;
    std::wstring note = tokenBusy_ ? std::wstring(L"Asking GitHub whose it is...") : bad ? tokenErr_ : std::wstring(L"Kept encrypted for your Windows account, and only ever sent to GitHub.");
    ui.text(RectF(r.l + 16, box.b + 8, r.r - 12, r.b - 6), note, 12.f, bad ? ui.pal.danger : ui.pal.dim);

    uint32_t id = ui.id("ghuser");
    if (!ui.focused(id)) userBuf_ = k.githubUser;
    RectF u = row(L"Or only the public ones of", L"A GitHub user or organisation, no token needed", clampf(c_.w * 0.38f, 170.f, 250.f), 60);
    bool done = false;
    ui.textBox(id, u, userBuf_, L"User name", L"\xE77B", &done);
    if (boxDone(id, done)) {
      std::wstring v = trim(userBuf_);
      if (!v.empty() && v[0] == L'@') v.erase(0, 1);
      if (v != k.githubUser) {
        if (!v.empty() && !github::validUser(v)) {
          say(L"That is not a GitHub user name");
        } else {
          k.githubUser = v;
          changed();
          d.busy = false;
          loadSource(kSrcGithub, true);
        }
      }
      if (done) ui.clearFocus();
    }
  }
  segRow("ghopens", L"A click on a repository opens", L"On the wheel. Right-click it there for the other pages", k.repoOpens,
         {L"Repository", L"Releases", L"Issues", L"Pulls", L"Actions"}, 420);
}

void SettingsWindow::foldersBody() {
  Connectors& k = app_.cfg.connectors;
  SourceData& d = src_[kSrcFolders];
  section(L"Where your projects are", L"The folders inside these are listed. Nothing inside them is read, but the name of a logo file.");
  for (size_t i = 0; i < k.folderRoots.size(); i++) {
    RectF b = row(k.folderRoots[i].c_str(), nullptr, 34);
    if (ui.iconButton(ui.id("froot", (int)i), b, L"\xE711", L"Take it off the list", true, 11.f)) {
      std::wstring gone = k.folderRoots[i];
      after([this, gone] {
        auto& v = app_.cfg.connectors.folderRoots;
        v.erase(std::remove(v.begin(), v.end(), gone), v.end());
        changed();
        src_[kSrcFolders].busy = false;
        loadSource(kSrcFolders, true);
      });
    }
  }
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 48);
    c_.y += 52;
    ui.card(r, 8);
    if (ui.button(ui.id("fadd"), RectF(r.l + 10, r.t + 8, r.l + 10 + 160, r.b - 8), L"Add a folder", Btn::Standard, L"\xE8F4")) {
      after([this] {
        std::wstring f = pickFile(hwnd_, L"Choose the folder your projects are in", true);
        if (f.empty()) return;
        auto& v = app_.cfg.connectors.folderRoots;
        if (std::find_if(v.begin(), v.end(), [&](const std::wstring& q) { return toLower(q) == toLower(f); }) != v.end() || v.size() >= 20) return;
        v.push_back(f);
        changed();
        src_[kSrcFolders].busy = false;
        loadSource(kSrcFolders, true);
      });
    }
    if (k.folderRoots.empty()) ui.text(RectF(r.l + 184, r.t, r.r - 10, r.b), L"For example the folder all your repositories are cloned into", 12.f, ui.pal.dim);
  }
  bool code = !folders::codeExe().empty();
  segRow("fopens", L"A click on a folder opens it in", code ? L"On the wheel. Right-click it there for the others" : L"VS Code is not installed: it opens in Explorer instead", k.folderOpens,
         {L"VS Code", L"Explorer", L"Terminal"}, 330);
  (void)d;
}

void SettingsWindow::gamesBody() {
  Connectors& k = app_.cfg.connectors;
  bool ch = false;
  ch |= toggleRow("gsteam", L"Steam", L"Its games and the covers its library shows", k.steam);
  ch |= toggleRow("gepic", L"Epic Games", L"The games the Epic Games Launcher installed", k.epic);
  ch |= toggleRow("ggog", L"GOG", L"The games GOG Galaxy installed", k.gog);
  if (ch) {
    src_[kSrcGames].busy = false;
    loadSource(kSrcGames, true);
  }
  para(L"A click starts the game through its launcher. A profile of its own, with the Carousel or Hand of cards arrangement, makes a good games shelf.", 12.5f, 400);
}

void SettingsWindow::soundBody() {
  Connectors& k = app_.cfg.connectors;
  toggleRow("smarks", L"Mark the output in use on the wheel", L"Windows is asked each time the wheel opens", k.soundMarks);
  para(L"Pin each output you switch between, or just Next output: one item that moves the sound to the next output with every click.", 12.5f, 400);
}

void SettingsWindow::n8nBody() {
  Connectors& k = app_.cfg.connectors;
  SourceData& d = src_[kSrcN8n];
  {
    uint32_t id = ui.id("n8url");
    if (!ui.focused(id)) n8nUrlBuf_ = k.n8nUrl;
    bool enter = false;
    RectF r = row(L"n8n's address", L"Where its editor opens in the browser", clampf(c_.w * 0.4f, 190.f, 290.f), 60);
    ui.textBox(id, r, n8nUrlBuf_, L"http://localhost:5678", nullptr, &enter);
    if (boxDone(id, enter)) {
      std::wstring v = trim(n8nUrlBuf_);
      while (!v.empty() && v.back() == L'/') v.pop_back();
      if (!v.empty() && v.find(L"://") == std::wstring::npos) v = L"http://" + v;
      if (v != k.n8nUrl) {
        if (!n8n::validBase(v)) {
          say(L"That address cannot be used. Try http://localhost:5678");
        } else {
          k.n8nUrl = v;
          changed();
          d.busy = false;
          loadSource(kSrcN8n, true);
        }
      }
      if (enter) ui.clearFocus();
    }
  }
  if (!k.n8nKey.empty()) {
    RectF b = row(L"API key saved", L"Kept encrypted for your Windows account, and only ever sent to n8n", 118, 60);
    if (ui.button(ui.id("n8out"), b, L"Remove", Btn::Standard, L"\xE74D")) {
      k.n8nKey.clear();
      changed();
      d.busy = false;
      loadSource(kSrcN8n, true);
      say(L"The n8n key is gone from this PC");
    }
  } else {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 146);
    c_.y += 150;
    ui.card(r, 8);
    ui.text(RectF(r.l + 16, r.t + 9, r.r - 12, r.t + 31), L"An API key from n8n", 13.5f, ui.pal.text);
    ui.text(RectF(r.l + 16, r.t + 30, r.r - 12, r.t + 50), L"Made in n8n under Settings > n8n API. It lists, starts and switches your workflows.", 12.f, ui.pal.dim);
    bool enter = false;
    float bw = 86, mw = clampf(r.w() * 0.26f, 120.f, 150.f);
    RectF box(r.l + 14, r.t + 58, r.r - 14 - mw - 8 - bw - 8, r.t + 92);
    ui.textBox(ui.id("n8key"), box, n8nKeyBuf_, L"Paste it here", L"\xE8D7", &enter, true);
    bool can = !trim(n8nKeyBuf_).empty() && !n8nKeyBusy_;
    if (ui.button(ui.id("n8save"), RectF(box.r + 8, box.t, box.r + 8 + bw, box.b), n8nKeyBusy_ ? L"Asking" : L"Save", Btn::Accent, nullptr, can) || (enter && can)) saveN8nKey();
    RectF mk(r.r - 14 - mw, box.t, r.r - 14, box.b);
    ui.tooltip(mk, L"Opens n8n's API settings in your browser");
    if (ui.button(ui.id("n8make"), mk, L"Make one", Btn::Standard, L"\xE8A7") && n8n::validBase(k.n8nUrl))
      ShellExecuteW(hwnd_, L"open", (k.n8nUrl + L"/settings/api").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    bool bad = !n8nKeyErr_.empty() && !n8nKeyBusy_;
    std::wstring note = n8nKeyBusy_ ? std::wstring(L"Asking n8n whether it fits...") : bad ? n8nKeyErr_ : std::wstring(L"Kept encrypted for your Windows account, and only ever sent to n8n.");
    ui.text(RectF(r.l + 16, box.b + 8, r.r - 12, r.b - 6), note, 12.f, bad ? ui.pal.danger : ui.pal.dim);
  }
  segRow("n8click", L"A click on a workflow", L"Run: through its webhook or form, while it is active", k.n8nClick, {L"Open it", L"Run it"}, 260);
  toggleRow("n8marks", L"Mark active workflows on the wheel", L"A failed last run turns the mark red. n8n is asked each time the wheel opens", k.n8nMarks);
}

// ---------------------------------------------------------------- the Pins page
void SettingsWindow::sourceMenu(RectF b, const Pin*) {
  Connectors& k = app_.cfg.connectors;
  std::vector<int> rows{kSrcApps};
  for (int i = 0; i < kSvcCount; i++)
    if (serviceOn(k, (Svc)i)) rows.push_back(1 + i);
  bool none = rows.size() == 1;
  const float w = 286, rh = 40;
  float h = 8 + rows.size() * rh + 10 + (none ? 54.f : rh) + 6;
  RectF pr(b.r - w, b.b + 6, b.r, b.b + 6 + h);
  if (pr.l < ui.view.l + 6) pr = pr.offset(ui.view.l + 6 - pr.l, 0);
  if (pr.b > ui.view.b - 6) pr = pr.offset(0, b.t - 6 - h - pr.t);
  ui.openPopup(ui.id("addmore"), pr, [this, pr, rh, rows, none] {
    auto line = [&](RectF q, uint32_t ci, const wchar_t* glyph, const std::wstring& name, const std::wstring& right, bool on, const std::wstring& sub = {}) {
      bool hv = ui.hot(q);
      if (hv) ui.cursor = LoadCursorW(nullptr, IDC_HAND);
      ui.p->rrect(q, 6, (ui.pal.dark ? Color(1, 1, 1, 0.09f) : Color(0, 0, 0, 0.05f)).alpha(on ? 0.8f : ui.anim(ci, hv ? 1.f : 0.f)));
      if (on) ui.p->rrect(RectF::xywh(q.l + 1, q.cy() - 8, 3, 16), 1.5f, ui.pal.accent);
      ui.glyph(RectF::xywh(q.l + 10, q.t, 24, q.h()), glyph, 15.f, ui.pal.accent);
      if (sub.empty()) {
        ui.text(RectF(q.l + 44, q.t, q.r - 64, q.b), name, 13.5f, ui.pal.text, on ? 600 : 400);
      } else {
        ui.text(RectF(q.l + 44, q.t + 6, q.r - 10, q.t + 26), name, 13.5f, ui.pal.accent, 600);
        ui.text(RectF(q.l + 44, q.t + 25, q.r - 10, q.b - 6), sub, 11.5f, ui.pal.dim);
      }
      if (!right.empty()) ui.text(RectF(q.r - 76, q.t, q.r - 10, q.b), right, 12.f, ui.pal.dim, 400, Align::Right);
      return ui.press(ci, q);
    };
    for (size_t i = 0; i < rows.size(); i++) {
      int s = rows[i];
      const wchar_t* glyph = s == kSrcApps ? kAppsGlyph : serviceInfo(svcOf(s)).glyph;
      std::wstring name = s == kSrcApps ? L"Installed apps" : serviceInfo(svcOf(s)).list;
      std::wstring right = s == kSrcApps ? (appsLoaded_ ? std::to_wstring(apps_.size()) : L"") : src_[s].done && src_[s].ok ? std::to_wstring(src_[s].items.size()) : L"";
      if (line(RectF::xywh(pr.l + 6, pr.t + 8 + i * rh, pr.w() - 12, rh - 2), ui.id("srcrow", s), glyph, name, right, s == source_) && s != source_) {
        ui.closePopup();
        source_ = s;
        search_.clear();  // words typed for one list would only hide the next
        ui.scrollTo(ui.id("svclist"), 0);
        loadSource(s);
      }
    }
    float y = pr.t + 8 + rows.size() * rh + 4;
    ui.divider(RectF(pr.l + 12, y, pr.r - 12, y + 1));
    RectF q = RectF::xywh(pr.l + 6, y + 6, pr.w() - 12, none ? 52.f : rh - 2);
    if (none ? line(q, ui.id("srcrow", 99), L"\xE71B", L"Turn on connectors", L"", false, L"Docker, GitHub, games, n8n and more")
             : line(q, ui.id("srcrow", 99), L"\xE713", L"Connectors settings", L"", false)) {
      ui.closePopup();
      page_ = kConnectors;
    }
  });
}

void SettingsWindow::serviceList(RectF in, const Pin* group) {
  const int s = source_;
  const Svc v = svcOf(s);
  const ServiceInfo& info = serviceInfo(v);
  SourceData& d = src_[s];
  loadSource(s);
  float y = in.t;
  ui.textBox(ui.id("search"), RectF(in.l, y, in.r, y + 34), search_, info.search, L"\xE721");
  y += 42;
  {  // which list this is, and how it stands
    RectF h(in.l, y, in.r, y + 26);
    y += 32;
    ui.glyph(RectF::xywh(h.l + 2, h.t, 20, h.h()), info.glyph, 13.f, ui.pal.accent);
    std::wstring t = info.title;
    if (d.busy) t += L" \x00B7 asking...";
    else if (d.done && d.ok) {
      switch (v) {
        case Svc::Docker: t += L" \x00B7 " + std::to_wstring(d.running) + L" of " + std::to_wstring(d.total) + L" running"; break;
        case Svc::Github: t += L" \x00B7 " + std::to_wstring(d.total) + L" of " + d.login; break;
        case Svc::N8n: t += L" \x00B7 " + std::to_wstring(d.total) + L", " + std::to_wstring(d.running) + L" active"; break;
        default: t += L" \x00B7 " + std::to_wstring(d.total); break;
      }
    }
    ui.text(RectF(h.l + 28, h.t, h.r - 72, h.b), t, 12.5f, ui.pal.dim, 600);
    if (ui.iconButton(ui.id("svcagain"), RectF(h.r - 66, h.t - 3, h.r - 36, h.b + 3), L"\xE72C", L"Ask again", !d.busy, 12.f)) {
      d.busy = false;
      loadSource(s, true);
    }
    if (ui.iconButton(ui.id("svcback"), RectF(h.r - 32, h.t - 3, h.r - 2, h.b + 3), L"\xE711", L"Back to installed apps", true, 11.f)) {
      source_ = kSrcApps;
      search_.clear();
      return;
    }
  }
  if (!d.done || (d.busy && d.items.empty())) {
    spinner({in.cx(), y + 30}, 12);
    ui.text(RectF(in.l, y + 50, in.r, y + 76), L"Asking " + std::wstring(info.title) + L"...", 13.f, ui.pal.dim, 400, Align::Center);
    return;
  }
  if (!d.ok) {
    float th = ui.textHeight(d.err, 13.f, in.w() - 24);
    ui.text(RectF(in.l + 12, y + 8, in.r - 12, y + 12 + th), d.err, 13.f, ui.pal.dim, 400, Align::Center, VAlign::Top, true);
    float by = y + 24 + th;
    std::wstring exe = v == Svc::Docker ? docker::desktopExe() : std::wstring();
    if (v == Svc::Docker && !exe.empty()) {
      if (ui.button(ui.id("svcdesk"), RectF(in.cx() - 100, by, in.cx() + 100, by + 36), L"Start Docker Desktop", Btn::Accent, L"\xE768")) {
        ShellExecuteW(hwnd_, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        say(L"Docker Desktop is starting. Ask again in a minute");
      }
    } else if (v != Svc::Docker && v != Svc::Sound && ui.button(ui.id("svcsetup"), RectF(in.cx() - 90, by, in.cx() + 90, by + 36), L"Open Connectors", Btn::Accent, L"\xE71B")) {
      page_ = kConnectors;
      folded_[info.id] = false;
    }
    return;
  }
  std::vector<const ServiceItem*> shown;
  std::wstring want = toLower(trim(search_));
  for (auto& it : d.items)
    if (fits(it.find, want)) shown.push_back(&it);
  if (shown.empty()) {
    ui.text(RectF(in.l, y, in.r, y + 60), d.items.empty() ? L"There is nothing to show yet" : L"Nothing matches", 13.f, ui.pal.dim, 400, Align::Center);
    return;
  }
  RectF list(in.l - 4, y, in.r + 8, in.b);
  const float rh = 46;
  float off = ui.beginScroll(ui.id("svclist"), list, shown.size() * rh);
  for (size_t i = 0; i < shown.size(); i++) {
    RectF q = RectF::xywh(list.l, list.t + off + i * rh, list.w() - 14, rh - 2);
    if (q.b < list.t || q.t > list.b) continue;
    serviceRow(q, *shown[i], group, ui.id(narrow(shown[i]->target), s));
  }
  ui.endScroll();
}

void SettingsWindow::serviceRow(RectF q, const ServiceItem& it, const Pin* group, uint32_t id) {
  std::wstring low = toLower(it.target);
  auto pinnedIn = [&](const std::vector<Pin>& pins) {
    auto same = [&](const Pin& p) { return p.kind == Pin::Kind::Service && p.service == it.service && toLower(p.target) == low; };
    for (auto& p : pins) {
      if (same(p)) return true;
      for (auto& c : p.children)
        if (same(c)) return true;
    }
    return false;
  };
  auto& pins = app_.cfg.profile().pins;
  bool pinned = group ? pinnedIn(group->children) : pinnedIn(pins);
  bool elsewhere = group && !pinned && pinnedIn(pins);  // in this profile, outside the group
  bool h = ui.hot(q);
  float a = ui.anim(id, h ? 1.f : 0.f);
  ui.p->rrect(q, 7, (ui.pal.dark ? Color(1, 1, 1, 0.06f) : Color(0, 0, 0, 0.035f)).alpha(a));
  V2 c{q.l + 24, q.cy()};
  Svc v = serviceOf(it.service);
  Color back = ui.pal.dark ? Color::hex(0x26272D) : Color::hex(0xFFFFFF);
  auto dot = [&](V2 at, bool on) {  // running, in use, active
    ui.p->circle(at, 5.5f, back);
    ui.p->circle(at, 3.8f, on ? kGood : ui.pal.faint);
  };
  if (v == Svc::Docker || v == Svc::N8n) {
    RectF t = RectF::xywh(c.x - 14, c.y - 14, 28, 28);
    ui.p->rrect(t, 7, ui.pal.accent.withA(0.14f));
    ui.glyph(t, v == Svc::N8n ? serviceInfo(v).glyph : it.project ? L"\xE81E" : L"\xF158", 15.f, ui.pal.accent);
    dot({t.r - 1, t.b - 1}, it.running);
  } else {
    Pin tmp = servicePin(it);
    drawPinIcon(tmp, c, 26);
    if (v == Svc::Github && it.priv) {
      ui.p->circle({c.x + 11, c.y + 11}, 7, back);
      ui.glyph(RectF::xywh(c.x + 4, c.y + 4, 14, 14), L"\xE72E", 8.5f, ui.pal.text);
    }
    if (v == Svc::Sound && it.target != L"next") dot({c.x + 12, c.y + 12}, it.running);
  }
  ui.text(RectF(q.l + 46, q.t + 4, q.r - 42, q.t + 24), it.name, 13.5f, pinned ? ui.pal.dim : ui.pal.text);
  ui.text(RectF(q.l + 46, q.t + 22, q.r - 42, q.b - 4), it.sub, 11.5f, ui.pal.dim);
  if (pinned) {
    ui.glyph(RectF(q.r - 36, q.t, q.r - 8, q.b), L"\xE73E", 13, ui.pal.accent);
    return;
  }
  if (h) ui.cursor = LoadCursorW(nullptr, IDC_HAND);
  ui.glyph(RectF(q.r - 36, q.t, q.r - 8, q.b), elsewhere ? L"\xE8DE" : L"\xE710", 13, ui.pal.text.withA(lerp(0.35f, 1.f, a)));
  if (elsewhere) ui.tooltip(q, L"Pinned outside this group. Click to move it in");
  if (ui.press(id, q)) after([this, item = it] { addService(item); });
}

void SettingsWindow::addService(const ServiceItem& it) {
  Pin p = servicePin(it);
  Svc v = serviceOf(it.service);
  // A copy of a game's cover or a project's own logo, so the pin keeps it when the launcher's cache or the project changes.
  std::wstring pic = v == Svc::Folders ? folders::projectPicture(it.target) : v == Svc::Games ? it.picture : std::wstring();
  if (!pic.empty() && isPictureFile(pic)) {
    std::string bytes;
    p.icon = readFile(pic, bytes) ? keepPicture(bytes, it.name) : std::wstring();  // empty when it cannot be used
  }
  std::string id = p.id;
  addPins({p});
  // A container with a page of its own may offer a logo there, as a website does; n8n offers its own.
  std::wstring page = v == Svc::Docker && it.running ? it.page : v == Svc::N8n ? app_.cfg.connectors.n8nUrl : std::wstring();
  if (!page.empty() && app_.cfg.siteLogos)
    if (Pin* q = pinById(id); q && q->icon.empty()) app_.fetchLogo(id, page, q->icon, false, true);  // Docker's whale or a letter stays if none
}

// What a connector's pin shows when it is opened on the right.
void SettingsWindow::serviceFields(Pin& pin, RectF in, float& y, bool& ch) {
  Connectors& k = app_.cfg.connectors;
  Svc v = serviceOf(pin.service);
  bool project = v == Svc::Docker && pin.target.rfind(L"compose:", 0) == 0;
  static const wchar_t* const what[kSvcCount] = {L"Container", L"Repository", L"Folder", L"Game", L"Sound output", L"Workflow"};
  std::wstring shown = project ? pin.target.substr(8) : v == Svc::Sound && pin.target == L"next" ? L"The next one, each click" : pin.target;
  ui.text(RectF(in.l, y, in.r, y + 18), project ? L"Compose project" : v == Svc::Count ? L"Item" : what[(int)v], 12.f, ui.pal.dim, 600);
  RectF box(in.l, y + 20, in.r, y + 54);
  ui.p->rrect(box, 6, ui.pal.control.alpha(0.5f));
  ui.p->rrectStroke(box.inset(0.5f), 6, ui.pal.stroke, 1);
  ui.glyph(RectF(box.l + 8, box.t, box.l + 30, box.b), project ? L"\xE81E" : v == Svc::Count ? L"\xE71B" : serviceInfo(v).glyph, 13.f, ui.pal.dim);
  ui.text(RectF(box.l + 34, box.t, box.r - 8, box.b), shown, 13.5f, ui.pal.text);
  y += 62;
  if (!k.on(pin.service)) {
    std::wstring t = serviceTitle(pin.service) + L" is switched off in Connectors, so this stays off the wheel.";
    float th = ui.textHeight(t, 12.5f, in.w());
    ui.text(RectF(in.l, y, in.r, y + th + 2), t, 12.5f, ui.pal.danger, 400, Align::Left, VAlign::Top, true);
    y += th + 8;
    if (ui.link(ui.id("econn"), RectF(in.l, y, in.r, y + 20), L"Open Connectors", 12.5f)) {
      page_ = kConnectors;
      folded_[pin.service] = false;
    }
    y += 30;
  }
  std::vector<std::wstring> opts;
  int idx = 0;
  const char* const* verbs = nullptr;
  auto choices = [&](std::initializer_list<const wchar_t*> names, int now, const char* const* vs) {
    std::vector<const wchar_t*> n(names);
    opts.push_back(L"As set in Connectors (" + lowerFirst(n[(size_t)now]) + L")");
    for (size_t i = 0; i < n.size(); i++) {
      opts.push_back(n[i]);
      if (pin.action == vs[i]) idx = (int)i + 1;
    }
    verbs = vs;
  };
  switch (v) {
    case Svc::Docker: choices({L"Starts or stops it", L"Starts it and opens its page", L"Starts it", L"Restarts it"}, (int)k.dockerClick, kDockerVerbs); break;
    case Svc::Github: choices({L"Opens the repository", L"Opens its releases", L"Opens its issues", L"Opens its pull requests", L"Opens its actions"}, (int)k.repoOpens, kRepoVerbs); break;
    case Svc::Folders: choices({L"Opens it in VS Code", L"Opens it in Explorer", L"Opens it in a terminal"}, (int)k.folderOpens, kFolderVerbs); break;
    case Svc::N8n: choices({L"Opens it in n8n", L"Runs it"}, (int)k.n8nClick, kN8nVerbs); break;
    default: break;
  }
  if (!verbs) return;  // a game plays, an output plays: nothing to choose
  ui.text(RectF(in.l, y, in.r, y + 18), L"A click on the wheel", 12.f, ui.pal.dim, 600);
  if (ui.combo(ui.id("eaction"), RectF(in.l, y + 20, in.r, y + 54), idx, opts)) {
    pin.action = idx == 0 ? std::string() : verbs[idx - 1];
    ch = true;
  }
  y += 62;
}

// ---------------------------------------------------------------- pictures for the checks
void SettingsWindow::demoSource(int s, bool failed, bool menu) {
  sourceMenuOpen_ = menu;
  if (s <= kSrcApps || s >= kSrcCount) return;
  source_ = s;
  SourceData& d = src_[s];
  d = {};
  d.done = true;
  Svc v = svcOf(s);
  if (failed) {
    d.err = v == Svc::Docker ? L"Docker is not running." : v == Svc::Github ? L"Add your GitHub user name or a token in Connectors first." : v == Svc::N8n ? L"n8n does not answer at http://localhost:5678. Is it running?"
          : v == Svc::Games ? L"No games were found from Steam, Epic Games or GOG on this PC." : v == Svc::Folders ? L"Choose the folder your projects are in, under Connectors > Project folders." : L"No sound output is connected.";
    return;
  }
  d.ok = true;
  switch (v) {
    case Svc::Docker: {
      docker::Listing l;
      l.ok = true;
      auto add = [&](const char* id, const wchar_t* name, const wchar_t* image, bool up, const wchar_t* project, const wchar_t* service, int port, double made) {
        docker::Container c;
        c.id = std::string(id) + std::string(64 - strlen(id), '0');
        c.name = name;
        c.image = image;
        c.state = up ? L"running" : L"exited";
        c.project = project;
        c.service = service;
        if (port) c.ports.push_back(port);
        c.created = made;
        l.list.push_back(c);
      };
      add("a1", L"n8n-n8n-1", L"n8nio/n8n:latest", true, L"n8n", L"n8n", 5678, 1);
      add("a2", L"n8n-postgres-1", L"postgres:16", true, L"n8n", L"postgres", 5432, 0);
      add("b1", L"pgstack-db-1", L"postgres:17", true, L"pgstack", L"db", 5433, 2);
      add("b2", L"pgstack-pgadmin-1", L"dpage/pgadmin4", false, L"pgstack", L"pgadmin", 5050, 3);
      add("c1", L"ollama", L"ollama/ollama", false, L"", L"", 11434, 4);
      add("c2", L"redis", L"redis:7-alpine", false, L"", L"", 6379, 5);
      add("c3", L"portainer", L"portainer/portainer-ce", true, L"", L"", 9443, 6);
      d.total = (int)l.list.size();
      for (auto& c : l.list) d.running += c.running();
      d.items = dockerItems(l);
      break;
    }
    case Svc::Github: {
      github::Listing l;
      l.ok = true;
      l.login = L"octocat";
      auto add = [&](const wchar_t* full, const wchar_t* desc, bool priv, bool fork) {
        github::Repo r;
        r.full = full;
        r.desc = desc;
        r.priv = priv;
        r.fork = fork;
        l.list.push_back(r);
      };
      add(L"octocat/Hello-World", L"My first repository on GitHub!", false, false);
      add(L"octocat/Spoon-Knife", L"This repo is for demonstration purposes only.", false, false);
      add(L"octocat/linguist", L"Language Savant.", false, true);
      add(L"octocat/octocat.github.io", L"", false, false);
      add(L"octocat/notes", L"Private notes", true, false);
      add(L"octo-org/octo-repo", L"Shared with the organisation", true, false);
      d.login = l.login;
      d.total = (int)l.list.size();
      d.items = githubItems(l);
      break;
    }
    case Svc::Folders: {
      std::vector<folders::Folder> l;
      for (auto [name, git] : std::initializer_list<std::pair<const wchar_t*, bool>>{{L"accounting-app", true}, {L"invoice-scanner", true}, {L"notes", false}, {L"radial-taskbar", true}, {L"website", true}})
        l.push_back({L"D:\\Projects\\" + std::wstring(name), name, L"Projects", git});
      d.total = (int)l.size();
      d.items = folderItems(l);
      break;
    }
    case Svc::Games: {
      std::vector<games::Game> l = {{L"steam:1", L"Moss Kingdom", L"Steam", L""}, {L"steam:2", L"Star Courier", L"Steam", L""}, {L"epic:a:b:c", L"Tidal Racers", L"Epic Games", L""},
                                    {L"gog:3", L"The Clockwork Tower", L"GOG", L""}};
      d.total = (int)l.size();
      d.items = gameItems(l);
      break;
    }
    case Svc::Sound: {
      std::vector<sound::Device> l = {{L"{0.0.0.00000000}.{a}", L"Speakers (Realtek(R) Audio)", L"", true}, {L"{0.0.0.00000000}.{b}", L"Headset (USB Audio)", L"", false},
                                      {L"{0.0.0.00000000}.{c}", L"Monitor (Intel Display Audio)", L"", false}};
      d.total = (int)l.size();
      d.login = l[0].name;
      d.items = soundItems(l);
      break;
    }
    case Svc::N8n: {
      n8n::Listing l;
      l.ok = true;
      auto add = [&](const char* id, const wchar_t* name, bool active, const wchar_t* trigger, std::vector<std::wstring> tags) {
        n8n::Workflow w;
        w.id = id;
        w.name = name;
        w.active = active;
        w.trigger = trigger;
        w.path = trigger[0] ? L"demo" : L"";
        w.tags = std::move(tags);
        l.list.push_back(w);
      };
      add("a1", L"Daily report", true, L"webhook", {L"reports"});
      add("a2", L"Invoice import", true, L"", {L"accounting"});
      add("a3", L"Lead form", true, L"form", {});
      add("a4", L"Weekly backup", false, L"", {});
      d.total = (int)l.list.size();
      for (auto& w : l.list) d.running += w.active;
      d.items = n8nItems(l, L"http://localhost:5678");
      break;
    }
    default: break;
  }
}

}  // namespace rt
