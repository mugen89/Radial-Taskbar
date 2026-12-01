// Settings: the Connectors page, and what the connectors offer on the Pins page (the "..." beside Taskbar).
#include <process.h>

#include <cwctype>

#include "app.h"
#include "settings.h"

namespace rt {

namespace {
const char* const kFoldKeys[] = {"docker", "github"};  // the sections of the Connectors page, top to bottom
const char* const kSourceService[] = {"", "docker", "github"};
const wchar_t* const kSourceName[] = {L"Installed apps", L"Docker containers", L"GitHub repositories"};
const wchar_t* const kSourceGlyph[] = {L"\xF0E2", L"\xF158", L"\xE943"};
const Color kGood = Color::hex(0x35C27A);

struct SourceAsk {
  int source = 0;
  uint32_t serial = 0;
  HWND notify = nullptr;
  std::wstring host, user;
  std::string token;   // only for this question, wiped afterwards
  bool check = false;  // a new token to try before it is kept
};

struct SourceAnswer {
  int source = 0;
  uint32_t serial = 0;
  bool ok = false, check = false;
  std::wstring err, login;
  std::vector<ServiceItem> items;
  int running = 0, total = 0;
  std::string kept;    // the token that works, encrypted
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
  if (a->check) {
    r->ok = github::whoAmI(a->token, r->login, r->err);
    if (r->ok && (r->kept = protectSecret(a->token)).empty()) {
      r->ok = false;
      r->err = L"Windows could not keep the token safe, so it was not saved.";
    }
  } else if (a->source == SettingsWindow::kSrcDocker) {
    docker::Listing l = docker::list(a->host);
    r->ok = l.ok;
    r->err = l.err;
    r->total = (int)l.list.size();
    for (auto& c : l.list) r->running += c.running();
    r->items = dockerItems(l);
  } else {
    github::Listing l = github::list(a->token, a->user);
    r->ok = l.ok;
    r->err = l.err;
    r->login = l.login;
    r->total = (int)l.list.size();
    r->items = githubItems(l);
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
  a->host = k.dockerHost;
  a->user = trim(k.githubUser);
  if (s == kSrcGithub) {
    std::wstring why;
    if (!k.githubToken.empty() && !unprotectSecret(k.githubToken, a->token)) why = L"The saved token cannot be read by this Windows account. Add it again in Connectors.";
    else if (a->token.empty() && a->user.empty()) why = L"Add your GitHub user name or a token in Connectors first.";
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
  }
  a->serial = ++d.serial;
  d.busy = true;
  if (!startAsk(a)) d.busy = false;
}

void SettingsWindow::sourceArrived(void* p) {
  std::unique_ptr<SourceAnswer> r((SourceAnswer*)p);
  invalidate();
  Connectors& k = app_.cfg.connectors;
  if (r->check) {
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
  a->check = true;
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

void SettingsWindow::sourceStatus(int s, std::wstring& line, bool& good) {
  const SourceData& d = src_[s];
  Connectors& k = app_.cfg.connectors;
  good = false;
  if (!k.on(kSourceService[s])) {
    line = L"Off: its pins stay in your list but leave the wheel";
    return;
  }
  if (d.busy && !d.done) {
    line = s == kSrcDocker ? L"Asking Docker..." : L"Asking GitHub...";
    return;
  }
  if (!d.done) {
    line.clear();
    return;
  }
  if (!d.ok) {
    line = s == kSrcGithub && k.githubToken.empty() && trim(k.githubUser).empty() ? L"Not set up yet: add a token or a user name below" : d.err;
    return;
  }
  good = true;
  if (s == kSrcDocker) {
    line = d.total ? L"Docker answers: " + std::to_wstring(d.total) + (d.total == 1 ? L" container, " : L" containers, ") + std::to_wstring(d.running) + L" running"
                   : L"Docker answers. It has no containers yet";
  } else {
    line = std::to_wstring(d.total) + (d.total == 1 ? L" repository of " : L" repositories of ") + d.login + (k.githubToken.empty() ? L", public ones only" : L"");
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
  for (auto k : kFoldKeys) folded_[k] = fold;
}

void SettingsWindow::foldAllButton(RectF r) {
  bool open = false;
  for (auto k : kFoldKeys) open |= !folded_[k];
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
  } else if (on && ui.iconButton(ui.id(key, 0xF03), again, L"\xE72C", source == kSrcDocker ? L"Ask Docker again" : L"Ask GitHub again", true, 12.f)) {
    src_[source].busy = false;
    loadSource(source, true);
  }
  if (ui.toggle(ui.id(key, 0xF02), sw, on)) {
    changed(true);
    if (!on && source_ != kSrcApps && !app_.cfg.connectors.on(kSourceService[source_])) source_ = kSrcApps;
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
  if (k.docker) loadSource(kSrcDocker);
  if (k.github) loadSource(kSrcGithub);
  c_.y += 6;
  std::wstring line;
  bool good = false;
  sourceStatus(kSrcDocker, line, good);
  if (foldCard("docker", kSrcDocker, kSourceGlyph[kSrcDocker], L"Docker", line, k.docker)) {
    dockerBody();
    endFold();
  }
  sourceStatus(kSrcGithub, line, good);
  if (foldCard("github", kSrcGithub, kSourceGlyph[kSrcGithub], L"GitHub", line, k.github)) {
    githubBody();
    endFold();
  }
  c_.y += 4;
  ui.text(RectF::xywh(c_.x + 2, c_.y, c_.w, 20), L"Add what they offer on the Pins page, with the \x2026 button beside Taskbar.", 12.5f, ui.pal.dim);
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

// ---------------------------------------------------------------- the Pins page
void SettingsWindow::sourceMenu(RectF b, const Pin*) {
  const float w = 268, rh = 40, h = 8 + (float)kSrcCount * rh + 10 + rh + 6;
  RectF pr(b.r - w, b.b + 6, b.r, b.b + 6 + h);
  if (pr.l < ui.view.l + 6) pr = pr.offset(ui.view.l + 6 - pr.l, 0);
  if (pr.b > ui.view.b - 6) pr = pr.offset(0, b.t - 6 - h - pr.t);
  ui.openPopup(ui.id("addmore"), pr, [this, pr, rh] {
    Connectors& k = app_.cfg.connectors;
    auto line = [&](RectF q, uint32_t ci, const wchar_t* glyph, const std::wstring& name, const std::wstring& right, bool dim, bool on) {
      bool hv = ui.hot(q);
      if (hv) ui.cursor = LoadCursorW(nullptr, IDC_HAND);
      ui.p->rrect(q, 6, (ui.pal.dark ? Color(1, 1, 1, 0.09f) : Color(0, 0, 0, 0.05f)).alpha(on ? 0.8f : ui.anim(ci, hv ? 1.f : 0.f)));
      if (on) ui.p->rrect(RectF::xywh(q.l + 1, q.cy() - 8, 3, 16), 1.5f, ui.pal.accent);
      ui.glyph(RectF::xywh(q.l + 10, q.t, 24, q.h()), glyph, 15.f, dim ? ui.pal.faint : ui.pal.accent);
      ui.text(RectF(q.l + 44, q.t, q.r - 64, q.b), name, 13.5f, dim ? ui.pal.dim : ui.pal.text, on ? 600 : 400);
      if (!right.empty()) ui.text(RectF(q.r - 76, q.t, q.r - 10, q.b), right, 12.f, ui.pal.dim, 400, Align::Right);
      return ui.press(ci, q);
    };
    for (int s = 0; s < kSrcCount; s++) {
      bool off = s != kSrcApps && !k.on(kSourceService[s]);
      std::wstring right = off ? L"Off" : s == kSrcApps ? (appsLoaded_ ? std::to_wstring(apps_.size()) : L"") : src_[s].done && src_[s].ok ? std::to_wstring(src_[s].items.size()) : L"";
      if (line(RectF::xywh(pr.l + 6, pr.t + 8 + s * rh, pr.w() - 12, rh - 2), ui.id("srcrow", s), kSourceGlyph[s], kSourceName[s], right, off, s == source_)) {
        ui.closePopup();
        if (off) {  // to the switch that turns it on
          page_ = kConnectors;
          folded_[kSourceService[s]] = false;
          say(serviceTitle(kSourceService[s]) + L" is switched off. Turn it on here");
        } else if (s != source_) {
          source_ = s;
          search_.clear();  // words typed for apps would only hide containers
          ui.scrollTo(ui.id("svclist"), 0);
          loadSource(s);
        }
      }
    }
    float y = pr.t + 8 + (float)kSrcCount * rh + 4;
    ui.divider(RectF(pr.l + 12, y, pr.r - 12, y + 1));
    if (line(RectF::xywh(pr.l + 6, y + 6, pr.w() - 12, rh - 2), ui.id("srcrow", 99), L"\xE713", L"Connectors settings", L"", false, false)) {
      ui.closePopup();
      page_ = kConnectors;
    }
  });
}

void SettingsWindow::serviceList(RectF in, const Pin* group) {
  const int s = source_;
  SourceData& d = src_[s];
  loadSource(s);
  float y = in.t;
  ui.textBox(ui.id("search"), RectF(in.l, y, in.r, y + 34), search_, s == kSrcDocker ? L"Search containers" : L"Search repositories", L"\xE721");
  y += 42;
  {  // which list this is, and how it stands
    RectF h(in.l, y, in.r, y + 26);
    y += 32;
    ui.glyph(RectF::xywh(h.l + 2, h.t, 20, h.h()), kSourceGlyph[s], 13.f, ui.pal.accent);
    std::wstring t = s == kSrcDocker ? L"Docker" : L"GitHub";
    if (d.busy) t += L" \x00B7 asking...";
    else if (d.done && d.ok && s == kSrcDocker) t += L" \x00B7 " + std::to_wstring(d.running) + L" of " + std::to_wstring(d.total) + L" running";
    else if (d.done && d.ok) t += L" \x00B7 " + std::to_wstring(d.total) + L" of " + d.login;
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
    ui.text(RectF(in.l, y + 50, in.r, y + 76), s == kSrcDocker ? L"Asking Docker..." : L"Asking GitHub...", 13.f, ui.pal.dim, 400, Align::Center);
    return;
  }
  if (!d.ok) {
    float th = ui.textHeight(d.err, 13.f, in.w() - 24);
    ui.text(RectF(in.l + 12, y + 8, in.r - 12, y + 12 + th), d.err, 13.f, ui.pal.dim, 400, Align::Center, VAlign::Top, true);
    float by = y + 24 + th;
    std::wstring exe = s == kSrcDocker ? docker::desktopExe() : std::wstring();
    if (s == kSrcDocker && !exe.empty()) {
      if (ui.button(ui.id("svcdesk"), RectF(in.cx() - 100, by, in.cx() + 100, by + 36), L"Start Docker Desktop", Btn::Accent, L"\xE768")) {
        ShellExecuteW(hwnd_, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        say(L"Docker Desktop is starting. Ask again in a minute");
      }
    } else if (s == kSrcGithub && ui.button(ui.id("svcsetup"), RectF(in.cx() - 90, by, in.cx() + 90, by + 36), L"Open Connectors", Btn::Accent, L"\xE71B")) {
      page_ = kConnectors;
      folded_["github"] = false;
    }
    return;
  }
  std::vector<const ServiceItem*> shown;
  std::wstring want = toLower(trim(search_));
  for (auto& it : d.items)
    if (fits(it.find, want)) shown.push_back(&it);
  if (shown.empty()) {
    const wchar_t* t = !d.items.empty() ? L"Nothing matches" : s == kSrcDocker ? L"Docker has no containers yet" : L"There are no repositories to show";
    ui.text(RectF(in.l, y, in.r, y + 60), t, 13.f, ui.pal.dim, 400, Align::Center);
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
  if (it.service == "docker") {
    RectF t = RectF::xywh(c.x - 14, c.y - 14, 28, 28);
    ui.p->rrect(t, 7, ui.pal.accent.withA(0.14f));
    ui.glyph(t, it.project ? L"\xE81E" : L"\xF158", 15.f, ui.pal.accent);
    ui.p->circle({t.r - 1, t.b - 1}, 5.5f, ui.pal.dark ? Color::hex(0x26272D) : Color::hex(0xFFFFFF));
    ui.p->circle({t.r - 1, t.b - 1}, 3.8f, it.running ? kGood : ui.pal.faint);
  } else {
    Pin tmp;
    tmp.kind = Pin::Kind::Service;
    tmp.service = it.service;
    tmp.name = it.name;
    drawPinIcon(tmp, c, 26);
    if (it.priv) {
      ui.p->circle({c.x + 11, c.y + 11}, 7, ui.pal.dark ? Color::hex(0x26272D) : Color::hex(0xFFFFFF));
      ui.glyph(RectF::xywh(c.x + 4, c.y + 4, 14, 14), L"\xE72E", 8.5f, ui.pal.text);
    }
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
  std::string id = p.id;
  addPins({p});
  // A container with a page of its own may offer a logo there, as a website does.
  if (it.service == "docker" && it.running && !it.page.empty() && app_.cfg.siteLogos)
    if (Pin* q = pinById(id); q && q->icon.empty()) app_.fetchLogo(id, it.page, q->icon, false, true);  // Docker's whale stays if none
}

// What a container or repository pin shows when it is opened on the right.
void SettingsWindow::serviceFields(Pin& pin, RectF in, float& y, bool& ch) {
  Connectors& k = app_.cfg.connectors;
  bool dk = pin.service == "docker", project = dk && pin.target.rfind(L"compose:", 0) == 0;
  ui.text(RectF(in.l, y, in.r, y + 18), dk ? (project ? L"Compose project" : L"Container") : pin.service == "github" ? L"Repository" : L"Item", 12.f, ui.pal.dim, 600);
  RectF box(in.l, y + 20, in.r, y + 54);
  ui.p->rrect(box, 6, ui.pal.control.alpha(0.5f));
  ui.p->rrectStroke(box.inset(0.5f), 6, ui.pal.stroke, 1);
  ui.glyph(RectF(box.l + 8, box.t, box.l + 30, box.b), dk ? (project ? L"\xE81E" : L"\xF158") : L"\xE943", 13.f, ui.pal.dim);
  ui.text(RectF(box.l + 34, box.t, box.r - 8, box.b), project ? pin.target.substr(8) : pin.target, 13.5f, ui.pal.text);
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
  if (dk) {
    static const wchar_t* const names[] = {L"Starts or stops it", L"Starts it and opens its page", L"Starts it", L"Restarts it"};
    opts.push_back(L"As set in Connectors (" + lowerFirst(names[(int)k.dockerClick]) + L")");
    for (int i = 0; i < 4; i++) {
      opts.push_back(names[i]);
      if (pin.action == kDockerVerbs[i]) idx = i + 1;
    }
  } else {
    static const wchar_t* const names[] = {L"Opens the repository", L"Opens its releases", L"Opens its issues", L"Opens its pull requests", L"Opens its actions"};
    opts.push_back(L"As set in Connectors (" + lowerFirst(names[(int)k.repoOpens]) + L")");
    for (int i = 0; i < 5; i++) {
      opts.push_back(names[i]);
      if (pin.action == kRepoVerbs[i]) idx = i + 1;
    }
  }
  ui.text(RectF(in.l, y, in.r, y + 18), L"A click on the wheel", 12.f, ui.pal.dim, 600);
  if (ui.combo(ui.id("eaction"), RectF(in.l, y + 20, in.r, y + 54), idx, opts)) {
    pin.action = idx == 0 ? std::string() : dk ? kDockerVerbs[idx - 1] : kRepoVerbs[idx - 1];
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
  if (failed) {
    d.err = s == kSrcDocker ? L"Docker is not running." : L"Add your GitHub user name or a token in Connectors first.";
    return;
  }
  d.ok = true;
  if (s == kSrcDocker) {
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
  } else {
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
  }
}

}  // namespace rt
