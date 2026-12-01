// Settings: profiles and their skins, news and updates, help, and about.
#include "app.h"
#include "settings.h"
#include "skin.h"

namespace rt {

namespace {
// What changed, newest first. Plain words: no links.
struct Change {
  const wchar_t* version;
  const wchar_t* when;
  std::vector<const wchar_t*> lines;
};
const Change kChanges[] = {
    {L"1.4.0", L"December 2026",
     {L"Layers: every profile belongs to a layer, and the wheel shows one layer at a time. Scrolling, Q and E move between its profiles; a click of the mouse wheel on the centre, or R, moves to the next layer (Settings > Profiles).",
      L"Anchoring: the wheel can always open on the same layer, and each layer can always start on the same profile. With both, it always starts from the same place. What used to be \"The wheel opens on\" carries over.",
      L"Four more connectors: project folders (open them in VS Code, Explorer or a terminal), games from Steam, Epic Games and GOG, sound outputs (one click switches between speakers and headset), and n8n workflows (open, run, switch on or off; a failed last run is marked in red).",
      L"Every connector is now off until you turn it on. The \x2026 button on the Pins page leads to Connectors while none is."}},
    {L"1.3.0", L"December 2026",
     {L"Connectors, a new page in the settings: pin Docker containers, whole Compose projects and GitHub repositories. Each service has its own switch, and every section folds away.",
      L"On the Pins page, the \x2026 button beside Taskbar lists your containers or repositories to add.",
      L"A container starts or stops with a click on the wheel, or starts and opens its web page. Running ones carry the same mark as running apps, and Docker Desktop is started first when it is not running. Right-click one for the rest.",
      L"A repository opens on GitHub: the repository, its releases, issues, pull requests or actions. Your user name lists the public ones; a token lists the private ones too and is kept encrypted for your Windows account."}},
    {L"1.2.0", L"November 2026",
     {L"Every profile can use the main arrangement or one of its own, such as a wheel for work and a carousel for games (Settings > Profiles). Switching profiles switches the arrangement too."}},
    {L"1.1.0", L"November 2026",
     {L"46 new skins, 76 in all: Frost, Dragon Scale, Crypt and Tarot, a space station and a living cell, a vault door and a film reel, pinball, slots and billiards, moonlight, lava and cherry blossom, marble, art deco and ink wash, doughnuts and balloons, and Digital Rain.",
      L"Background motion: while the wheel is open, the darkened desktop comes alive with digital rain, stars, snow, fireflies, embers, bubbles, petals or bats. Each skin brings its own; Settings > Effects turns it off or picks one for every skin.",
      L"The wheel can always open on the same profile (Settings > Profiles).",
      L"Help can be read in English or Bulgarian."}},
    {L"1.0.0", L"November 2026",
     {L"The first public version, and the first with skins: 30 come with it, each with its own artwork, motion, lettering and sounds. More can be imported as .rskin files, tuned in hue, saturation and brightness, and removed again.",
      L"Every profile can use the main skin, no skin, or a skin of its own. Layout, size and effects stay the same for all of them, and the centre keeps its size from one profile to the next.",
      L"Profiles can be locked: the wheel and scrolling skip them until you unlock them. One always stays unlocked.",
      L"Items move or copy to another profile from their right-click menu, or by dragging them onto that profile.",
      L"Apps, files and websites added while a group is open go straight into it, and pinned items move in with one click.",
      L"Twelve layouts, from the wheel to a dock strip, a carousel, a galaxy and a drum.",
      L"The wheel opens at the mouse pointer, and the scrolling direction can be reversed.",
      L"News, Help and About in the settings, and Uninstall.exe in the program folder.",
      L"It replaces the first Radial Taskbar and the test version Radial Taskbar 2, and takes over their pins."}},
};

void copyText(HWND h, const std::wstring& s) {
  if (!OpenClipboard(h)) return;
  EmptyClipboard();
  size_t cb = (s.size() + 1) * sizeof(wchar_t);
  if (HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, cb)) {
    if (void* q = GlobalLock(g)) {
      memcpy(q, s.c_str(), cb);
      GlobalUnlock(g);
      if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
  }
  CloseClipboard();
}

const wchar_t* const kSupportName = L"Radoslav Stefanov";
const wchar_t* const kSupportMail = L"RadoslavStefanov89@gmail.com";
}  // namespace

// Wrapped text in the column, moving it down.
float SettingsWindow::para(std::wstring_view s, float size, int weight, float indent) {
  float w = std::max(40.f, c_.w - 4 - indent);
  float h = ui.textHeight(s, size, w, weight);
  ui.text(RectF(c_.x + 2 + indent, c_.y, c_.x + 2 + indent + w, c_.y + h + 4), s, size, ui.pal.text, weight, Align::Left, VAlign::Top, true);
  c_.y += h + 7;
  return h;
}

// A small picture of a skin, or of the own style for none.
void SettingsWindow::skinThumb(RectF r, const std::string& id) {
  const SkinInfo* k = id.empty() ? nullptr : skins().info(id);
  ID2D1Bitmap1* b = k ? skinPreview(*k, r.w() * 1.5f) : nullptr;
  if (b) {
    D2D1_SIZE_F z = b->GetSize();
    float q = std::max(r.w() / z.width, r.h() / z.height);
    auto br = ui.p->image(b, {r.cx() - z.width * q * 0.5f, r.cy() - z.height * q * 0.5f}, q, 1.f);
    ui.p->rrect(r, 6, br.Get());
  } else if (k) {
    auto bg = ui.p->linear({r.l, r.t}, {r.r, r.b}, {{0, Color::hex(0x3A4660)}, {1, Color::hex(0x22283A)}});
    ui.p->rrect(r, 6, bg.Get());
    ui.glyph(r, L"\xE771", 16.f, Color(1, 1, 1, 0.6f));
  } else {
    thumb(ui.id("rowlook", rev_), r, 2, [&] { drawLookThumb(r, app_.cfg.style, 0); });
  }
  ui.p->rrectStroke(r.inset(0.5f), 6, ui.pal.stroke, 1);
}

// ---------------------------------------------------------------- profiles
void SettingsWindow::pageProfiles(RectF) {
  Config& k = app_.cfg;
  if (nowSec() - skinListAt_ > 1.5 && !headless_) {
    skinListAt_ = nowSec();
    if (skins().refreshIfChanged()) skinPics_.clear();
  }
  std::vector<std::string> ids;
  std::vector<std::wstring> names;
  for (auto& q : skins().list())
    if (q.error.empty() && !k.hidden(q.id)) {
      ids.push_back(q.id);
      names.push_back(q.name);
    }
  auto indexOf = [&](const std::string& id) {
    for (size_t i = 0; i < ids.size(); i++)
      if (ids[i] == id) return (int)i;
    return -1;
  };
  auto nameOf = [&](const std::string& id) -> std::wstring {
    if (id.empty()) return L"No skin";
    int i = indexOf(id);
    return i >= 0 ? names[(size_t)i] : widen(id);
  };
  float cw = std::min(270.f, c_.w * 0.42f);

  section(L"Main skin", L"Every profile set to Use main shows it. Sizes and effects are the same for all profiles.");
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 68);
    c_.y += 72;
    ui.card(r, 8);
    RectF pic = RectF::xywh(r.l + 10, r.t + 9, 66, 50);
    skinThumb(pic, k.skin);
    RectF cb(r.r - 14 - cw, r.cy() - 17, r.r - 14, r.cy() + 17);
    int users = 0;
    for (auto& p : k.profiles) users += p.skin.empty();
    ui.text(RectF(pic.r + 14, r.t + 12, cb.l - 12, r.t + 34), nameOf(k.skin), 14.f, ui.pal.text, 600);
    std::wstring sub = users == (int)k.profiles.size() ? L"Used by every profile" : users == 0 ? L"No profile uses it now" : L"Used by " + std::to_wstring(users) + L" of " + std::to_wstring(k.profiles.size()) + L" profiles";
    ui.text(RectF(pic.r + 14, r.t + 34, cb.l - 12, r.b - 10), sub, 12.f, ui.pal.dim);
    std::vector<std::wstring> opts{L"No skin"};
    opts.insert(opts.end(), names.begin(), names.end());
    int idx = k.skin.empty() ? 0 : indexOf(k.skin) >= 0 ? 1 + indexOf(k.skin) : -1;
    if (ui.combo(ui.id("mainskin"), cb, idx, opts) && idx >= 0) {
      k.skin = idx == 0 ? std::string() : ids[(size_t)idx - 1];
      changed();
    }
  }

  std::vector<std::wstring> arrangements;
  for (int t = 0; t < kLayoutCount; t++) arrangements.push_back(layoutTitle((LayoutType)t));
  section(L"Main arrangement", L"Every profile set to Use main is shown this way. Its rings, sizes and edges are set on the Layout page.");
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 56);
    c_.y += 60;
    ui.card(r, 8);
    RectF cb(r.r - 14 - cw, r.cy() - 17, r.r - 14, r.cy() + 17);
    int users = 0;
    for (auto& p : k.profiles) users += p.layout < 0;
    ui.text(RectF(r.l + 16, r.t + 7, cb.l - 12, r.t + 29), layoutTitle(k.layout), 14.f, ui.pal.text, 600);
    std::wstring sub = users == (int)k.profiles.size() ? L"Used by every profile" : users == 0 ? L"No profile uses it now" : L"Used by " + std::to_wstring(users) + L" of " + std::to_wstring(k.profiles.size()) + L" profiles";
    ui.text(RectF(r.l + 16, r.t + 29, cb.l - 12, r.b - 7), sub, 12.f, ui.pal.dim);
    int idx = (int)k.layout;
    if (ui.combo(ui.id("mainlay"), cb, idx, arrangements) && idx >= 0 && idx < kLayoutCount) {
      k.layout = (LayoutType)idx;
      changed();
    }
  }

  layerCards();

  section(L"Profiles", L"Each can use the main skin and arrangement, or its own. A locked profile stays off the wheel.");
  float lw = c_.w > 700 ? 92.f : 0.f;  // room for the words Skin and Arrangement beside the lists
  bool layered = k.layers.size() > 1;
  for (int i = 0; i < (int)k.profiles.size(); i++) {
    Profile& p = k.profiles[(size_t)i];
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, layered ? 128.f : 92.f);
    c_.y += r.h() + 4;
    if (r.b < ui.view.t - 100 || r.t > ui.view.b + 100) continue;
    ui.card(r, 8);
    if (i == k.activeProfile) ui.p->rrect(RectF(r.l, r.t + 12, r.l + 3, r.b - 12), 1.5f, p.color);
    RectF pic = RectF::xywh(r.l + 10, r.cy() - 25, 66, 50);
    skinThumb(pic, k.skinFor(p));
    RectF cb(r.r - 14 - cw, r.t + 10, r.r - 14, r.t + 42);                                         // skin
    RectF cl = layered ? RectF(cb.l, r.t + 48, cb.r, r.t + 80) : RectF(cb.l, r.b - 42, cb.r, r.b - 10);  // arrangement
    RectF cy(cb.l, r.t + 86, cb.r, r.t + 118);                                                     // layer
    if (lw > 0) {
      ui.text(RectF(cb.l - lw, cb.t, cb.l - 10, cb.b), L"Skin", 12.5f, ui.pal.dim, 400, Align::Right);
      ui.text(RectF(cl.l - lw, cl.t, cl.l - 10, cl.b), L"Arrangement", 12.5f, ui.pal.dim, 400, Align::Right);
      if (layered) ui.text(RectF(cy.l - lw, cy.t, cy.l - 10, cy.b), L"Layer", 12.5f, ui.pal.dim, 400, Align::Right);
    }
    if (layered) {
      std::vector<std::wstring> yopts;
      for (auto& l : k.layers) yopts.push_back(l.name);
      int yidx = k.layerOf(i);
      if (ui.combo(ui.id("player", i), cy, yidx, yopts) && yidx >= 0 && yidx < (int)k.layers.size() && k.layers[(size_t)yidx].id != p.layer) {
        p.layer = k.layers[(size_t)yidx].id;
        k.sanitize();  // an anchor it was may no longer fit its old layer
        changed(true);
      }
    }
    std::vector<std::wstring> lopts{L"Use main (" + std::wstring(layoutTitle(k.layout)) + L")"};
    lopts.insert(lopts.end(), arrangements.begin(), arrangements.end());
    int lidx = p.layout >= 0 && p.layout < kLayoutCount ? 1 + p.layout : 0;
    if (ui.combo(ui.id("play", i), cl, lidx, lopts) && lidx >= 0) {
      p.layout = lidx - 1;
      changed();
    }
    RectF lock(cb.l - lw - 44, r.cy() - 17, cb.l - lw - 10, r.cy() + 17);
    float tx = pic.r + 14;
    ui.p->circle({tx + 5, r.cy() - 11}, 5, p.locked ? p.color.withA(0.45f) : p.color);
    ui.text(RectF(tx + 16, r.cy() - 22, lock.l - 8, r.cy()), p.name, 14.f, ui.pal.text, 600);
    size_t items = 0;
    for (auto& q : p.pins) items += q.kind == Pin::Kind::Group ? q.children.size() : 1;
    std::wstring sub = std::to_wstring(items) + (items == 1 ? L" item" : L" items");
    if (p.locked) sub += L"  \x00B7  locked, the wheel skips it";
    if (i == k.activeProfile) sub += L"  \x00B7  in use";
    ui.text(RectF(tx, r.cy(), lock.l - 8, r.cy() + 22), sub, 12.f, ui.pal.dim);
    bool onlyOpen = !p.locked && k.unlockedCount() < 2;
    if (p.locked) ui.p->rrect(lock, 6, ui.pal.accent.withA(0.16f));
    if (ui.iconButton(ui.id("plk", i), lock, p.locked ? L"\xE72E" : L"\xE785",
                      p.locked ? L"Locked. Click to put it back on the wheel" : onlyOpen ? L"The wheel needs one profile that is not locked" : L"Lock: keep it off the wheel", p.locked || !onlyOpen))
      after([this, i, on = !p.locked] { setLocked(i, on); });
    std::vector<std::wstring> opts{L"Use main (" + nameOf(k.skin) + L")", L"No skin"};
    opts.insert(opts.end(), names.begin(), names.end());
    int idx = p.skin.empty() ? 0 : p.skin == Config::kNoSkin ? 1 : indexOf(p.skin) >= 0 ? 2 + indexOf(p.skin) : -1;
    if (ui.combo(ui.id("pskin", i), cb, idx, opts) && idx >= 0) {
      p.skin = idx == 0 ? std::string() : idx == 1 ? std::string(Config::kNoSkin) : ids[(size_t)idx - 2];
      changed();
    }
  }

  section(L"Where the wheel opens", L"Without anchors it opens where you left it.");
  bool several = k.layers.size() > 1;  // with one layer, anchoring it means nothing (the setting is kept)
  if (several) toggleRow("anclayer", L"Anchor the layer", L"The wheel always opens on the same layer", k.anchorLayer);
  if (several && k.anchorLayer) {
    std::vector<std::wstring> opts;
    int idx = 0;
    for (size_t l = 0; l < k.layers.size(); l++) {
      opts.push_back(k.layers[l].name);
      if (k.layers[l].id == k.startLayer) idx = (int)l;
    }
    RectF r = row(L"The layer it opens on", L"When that one is deleted: the first layer", 240);
    if (ui.combo(ui.id("startlayer"), r, idx, opts) && idx >= 0 && idx < (int)k.layers.size()) {
      k.startLayer = k.layers[(size_t)idx].id;
      changed();
    }
  }
  toggleRow("ancprof", L"Anchor the profile",
            several ? L"Each layer starts on the same profile: the one chosen under Layers above, or its first"
                    : L"The wheel always starts on the same profile: the one chosen under Layers above, or the first",
            k.anchorProfile);
  if (several && k.anchorLayer && k.anchorProfile) para(L"Both anchored: the wheel always starts from the same place.", 12.5f, 400);

  section(L"Switching");
  toggleRow("revscroll", L"Reverse scroll direction", L"Turning the mouse wheel down goes back a profile instead of forward", k.reverseScroll);
  toggleRow("hubp2", L"Profiles around the centre", L"Click one to switch to it. Q and E switch too", k.hubProfiles);
}

// The layers: their names and order, and the profile each one starts on while profiles are anchored.
void SettingsWindow::layerCards() {
  Config& k = app_.cfg;
  section(L"Layers", L"The wheel shows one layer at a time: scroll for its profiles, click the mouse wheel on the centre or press R for the next layer.");
  float cw = std::min(250.f, c_.w * 0.34f);
  int n = (int)k.layers.size();
  for (int l = 0; l < n; l++) {
    Layer& lay = k.layers[(size_t)l];
    std::vector<int> ps = k.layerProfiles(l);
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 60);
    c_.y += 64;
    ui.card(r, 8);
    bool here = l == k.layerNow();
    if (here) ui.p->rrect(RectF(r.l, r.t + 12, r.l + 3, r.b - 12), 1.5f, ui.pal.accent);
    ui.glyph(RectF::xywh(r.l + 12, r.t, 26, r.h()), L"\xE81E", 16.f, here ? ui.pal.accent : ui.pal.dim);
    float bx = r.r - 12;
    auto tool = [&](const char* key, const wchar_t* g, const wchar_t* tip, bool en) {
      RectF b(bx - 32, r.cy() - 16, bx, r.cy() + 16);
      bx -= 34;
      return ui.iconButton(ui.id(key, l), b, g, tip, en, 12.f);
    };
    if (tool("ldel", L"\xE74D", n > 1 ? L"Delete this layer: its profiles move to another one" : L"There is always one layer", n > 1)) after([this, l] { removeLayer(l); });
    if (tool("ldown", L"\xE70D", L"Move down: switching goes through the layers in this order", l + 1 < n))
      after([this, l] {
        if (l + 1 < (int)app_.cfg.layers.size()) std::swap(app_.cfg.layers[(size_t)l], app_.cfg.layers[(size_t)l + 1]);
        changed(true);
      });
    if (tool("lup", L"\xE70E", L"Move up: switching goes through the layers in this order", l > 0))
      after([this, l] {
        if (l > 0 && l < (int)app_.cfg.layers.size()) std::swap(app_.cfg.layers[(size_t)l], app_.cfg.layers[(size_t)l - 1]);
        changed(true);
      });
    if (tool("lname", L"\xE8AC", L"Rename", true)) {
      namingLayer_ = l;
      layerBuf_ = lay.name;
      ui.focusOn(ui.id("layername"));
    }
    RectF cb(bx - 6 - cw, r.cy() - 16, bx - 6, r.cy() + 16);
    bool anchor = k.anchorProfile && !ps.empty();
    if (anchor) {  // the profile it starts on
      std::vector<std::wstring> opts{L"Starts on its first profile"};
      int idx = 0;
      for (size_t q = 0; q < ps.size(); q++) {
        opts.push_back(L"Starts on " + k.profiles[(size_t)ps[q]].name);
        if (k.profiles[(size_t)ps[q]].id == lay.anchor) idx = (int)q + 1;
      }
      if (ui.combo(ui.id("lanchor", l), cb, idx, opts) && idx >= 0 && idx <= (int)ps.size()) {
        lay.anchor = idx == 0 ? std::string() : k.profiles[(size_t)ps[(size_t)idx - 1]].id;
        changed();
      }
    }
    float tr = anchor ? cb.l - 10 : bx - 6;
    if (namingLayer_ == l) {
      bool enter = false;
      uint32_t id = ui.id("layername");
      ui.textBox(id, RectF(r.l + 46, r.cy() - 16, tr, r.cy() + 16), layerBuf_, L"Layer name", nullptr, &enter);
      if (enter || !ui.focused(id)) {
        std::wstring nm = trim(layerBuf_).substr(0, 40);
        if (!nm.empty() && nm != lay.name) {
          lay.name = nm;
          changed(true);
        }
        namingLayer_ = -1;
        ui.clearFocus();
      }
      continue;
    }
    ui.text(RectF(r.l + 46, r.t + 9, tr, r.t + 31), lay.name, 14.f, ui.pal.text, 600);
    std::wstring sub;
    if (ps.empty()) sub = L"No profiles yet: choose this layer on a profile below";
    for (size_t q = 0; q < ps.size() && q < 4; q++) sub += (q ? L", " : L"") + k.profiles[(size_t)ps[q]].name;
    if (ps.size() > 4) sub += L" and " + std::to_wstring(ps.size() - 4) + L" more";
    if (k.anchorLayer && (k.startLayer == lay.id || (k.layerIndex(k.startLayer) < 0 && l == 0))) sub += L"  \x00B7  the wheel opens here";
    ui.text(RectF(r.l + 46, r.t + 30, tr, r.b - 8), sub, 12.f, ui.pal.dim);
    if (ui.hot(RectF(r.l + 46, r.t + 6, tr, r.b - 6)) && ui.pressed && ui.dbl) {
      namingLayer_ = l;
      layerBuf_ = lay.name;
      ui.focusOn(ui.id("layername"));
    }
  }
  RectF r = RectF::xywh(c_.x, c_.y, c_.w, 48);
  c_.y += 52;
  ui.card(r, 8);
  if (ui.button(ui.id("layeradd"), RectF(r.l + 10, r.t + 8, r.l + 160, r.b - 8), L"Add a layer", Btn::Standard, L"\xE710")) {
    k.newLayer(L"Layer " + std::to_wstring(k.layers.size() + 1));
    namingLayer_ = (int)k.layers.size() - 1;
    layerBuf_ = k.layers.back().name;
    ui.focusOn(ui.id("layername"));
    changed(true);
  }
  if (n == 1) ui.text(RectF(r.l + 176, r.t, r.r - 10, r.b), L"With one layer the wheel shows every profile, as before", 12.f, ui.pal.dim);
}

void SettingsWindow::removeLayer(int index) {
  Config& k = app_.cfg;
  if (k.layers.size() < 2 || index < 0 || index >= (int)k.layers.size()) return;
  std::string gone = k.layers[(size_t)index].id;
  std::wstring name = k.layers[(size_t)index].name;
  size_t moving = k.layerProfiles(index).size();
  int to = index == 0 ? 1 : 0;
  if (moving) {
    std::wstring q = L"Delete the layer \"" + name + L"\"? Its " + std::to_wstring(moving) + (moving == 1 ? L" profile moves" : L" profiles move") + L" to \"" +
                     k.layers[(size_t)to].name + L"\".";
    if (MessageBoxW(hwnd_, q.c_str(), L"Delete layer", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK) return;
  }
  int at = k.layerIndex(gone);  // looked up again: the list may have changed while the question was up
  if (at < 0 || k.layers.size() < 2) return;
  std::string into = k.layers[at == 0 ? 1 : 0].id;
  for (auto& p : k.profiles)
    if (p.layer == gone) p.layer = into;
  k.layers.erase(k.layers.begin() + at);
  namingLayer_ = -1;
  k.sanitize();
  say(L"Deleted the layer " + name);
  changed(true);
}

// ---------------------------------------------------------------- news
void SettingsWindow::startSetup(const std::wstring& file) {
  HINSTANCE r = ShellExecuteW(hwnd_, nullptr, file.c_str(), nullptr, dirName(file).c_str(), SW_SHOWNORMAL);
  say((INT_PTR)r > 32 ? L"The setup is starting" : L"The setup could not be started");
}

void SettingsWindow::pageNews(RectF) {
  Updater::Now u = updater_.now();
  using S = Updater::State;
  if (u.state == S::Ready && setupFor_ != u.file) {  // downloaded: the setup takes over, once
    setupFor_ = u.file;
    after([this, f = u.file] { startSetup(f); });
  }
  section(L"Updates", L"Only looks when you press the button. Your pins and settings stay when you update.");
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 88);
    c_.y += 92;
    ui.card(r, 8);
    float bw = 200;
    RectF b(r.r - bw - 16, r.cy() - 18, r.r - 16, r.cy() + 18);
    bool busy = u.state == S::Checking || u.state == S::Downloading;
    if (busy) {
      spinner({r.l + 34, r.cy()}, 12);
      ui.animating = true;
    } else {
      ui.glyph(RectF(r.l + 14, r.t, r.l + 54, r.b), u.state == S::Available ? L"\xE896" : u.state == S::Failed ? L"\xE7BA" : L"\xE895", 22.f, u.state == S::Failed ? ui.pal.danger : ui.pal.accent);
    }
    auto mb = [](uint64_t n) {
      wchar_t t[32];
      swprintf(t, 32, L"%.1f MB", n / 1048576.0);
      return std::wstring(t);
    };
    std::wstring line;
    switch (u.state) {
      case S::Idle: line = L"You have version " + widen(RT_VERSION_STR) + L". Press the button to look for a newer one."; break;
      case S::Checking: line = L"Looking for a newer version..."; break;
      case S::Latest: line = L"You have the newest version."; break;
      case S::Available: line = u.error.empty() ? L"Version " + u.version + L" is ready" + (u.size ? L" (" + mb(u.size) + L")" : L"") + L"." : u.error; break;
      case S::Downloading: line = L"Downloading version " + u.version + (u.size ? L": " + mb(u.got) + L" of " + mb(u.size) : L"..."); break;
      case S::Ready: line = L"Downloaded. The setup takes it from here: it closes this window and updates."; break;
      case S::Failed: line = u.error; break;
    }
    ui.text(RectF(r.l + 62, r.t + 16, b.l - 14, r.t + 40), RT_NAME L" " + widen(RT_VERSION_STR), 15.f, ui.pal.text, 600);
    ui.text(RectF(r.l + 62, r.t + 40, b.l - 14, r.b - 14), line, 12.5f, u.state == S::Failed || (u.state == S::Available && !u.error.empty()) ? ui.pal.danger : ui.pal.dim, 400,
            Align::Left, VAlign::Top, true);
    if (u.state == S::Downloading && u.size) {
      RectF bar(r.l + 62, r.b - 14, b.l - 14, r.b - 10);
      ui.p->rrect(bar, 2, ui.pal.text.withA(0.12f));
      ui.p->rrect(RectF(bar.l, bar.t, lerp(bar.l, bar.r, saturate((float)u.got / (float)u.size)), bar.b), 2, ui.pal.accent);
    }
    if (u.state == S::Available) {
      if (ui.button(ui.id("upget"), b, L"Download and install", Btn::Accent, L"\xE896")) updater_.download();
    } else if (u.state == S::Ready) {
      if (ui.button(ui.id("uprun"), b, L"Open the setup", Btn::Accent)) after([this, f = u.file] { startSetup(f); });
    } else {
      if (ui.button(ui.id("upcheck"), b, busy ? L"Please wait" : u.state == S::Latest ? L"Look again" : L"Check for updates", Btn::Standard, L"\xE895", !busy)) updater_.check();
    }
  }
  if ((u.state == S::Available || u.state == S::Downloading || u.state == S::Ready) && !u.notes.empty()) {
    section((L"New in " + u.version).c_str());
    para(u.notes, 13.f);
  }
  section(L"What is new");
  for (auto& ch : kChanges) {
    c_.y += 2;
    ui.text(RectF::xywh(c_.x + 2, c_.y, c_.w, 22), std::wstring(L"Version ") + ch.version, 14.f, ui.pal.text, 600);
    ui.text(RectF::xywh(c_.x + 2 + ui.textWidth(std::wstring(L"Version ") + ch.version, 14.f, 600) + 12, c_.y + 1, 200, 22), ch.when, 12.5f, ui.pal.dim);
    c_.y += 28;
    for (auto* l : ch.lines) {
      ui.text(RectF::xywh(c_.x + 6, c_.y, 12, 20), L"\x2022", 13.f, ui.pal.accent, 600);
      para(l, 13.f, 400, 16);
    }
    c_.y += 8;
  }
}

// ---------------------------------------------------------------- help
void SettingsWindow::pageHelp(RectF) {
  std::wstring key = hotkeyText(app_.cfg.hotkey);
  {  // only this page comes in another language
    int lang = app_.cfg.helpLang == "bg" ? 1 : 0;
    RectF r = RectF::xywh(c_.x, c_.y + 4, std::min(300.f, c_.w), 32);
    c_.y += 44;
    if (ui.segmented(ui.id("helplang"), r, lang, {L"English", L"\x0411\x044A\x043B\x0433\x0430\x0440\x0441\x043A\x0438"})) {
      app_.cfg.helpLang = lang ? "bg" : "";
      changed();
    }
  }
  struct Part {
    std::wstring title;
    std::vector<std::wstring> lines;
  };
  std::vector<Part> parts;
  if (app_.cfg.helpLang == "bg") {
    parts = {
        {L"Отваряне",
         {L"Натиснете " + key + L" (на страницата „Shortcut“ можете да изберете друга комбинация). Колелото се отваря при показалеца на мишката; на страницата „Layout“ можете да го поставите в средата на екрана.",
          L"Натиснете комбинацията за кратко и колелото остава отворено, докато не кликнете нещо. Или я задръжте, махнете с мишката към елемент и пуснете: той се отваря веднага. Страницата „Shortcut“ показва и другите начини.",
          L"Бутонът „Open it now“ (долу вляво тук) и иконата в областта за уведомления също го отварят."}},
        {L"Отваряне на приложения",
         {L"Посочете елемент или просто движете мишката към него: най-близкият светва. Кликнете, за да го отворите.",
          L"С клавиатурата: A и D (или стрелките) въртят, W и S посягат навън и обратно навътре, Space или F отваря, от 1 до 9 отварят по номер, Esc затваря.",
          L"Задръжте Shift, докато отваряте, или кликнете със средния бутон, за да стартирате нов прозорец, дори ако приложението вече работи.",
          L"Работещите приложения имат знак. Посочете такова с няколко прозореца и те се разгръщат като ветрило, за да изберете нужния.",
          L"Десен клик върху елемент дава още възможности: стартиране като администратор, отваряне на мястото на файла, премахване. От същото меню се сменят профили и скинове."}},
        {L"Профили",
         {L"Всеки профил е отделно колело. Завъртете колелцето на мишката над колелото, натиснете Q и E или кликнете някой от профилите около центъра, за да превключите.",
          L"Заключете профил, който ви трябва само от време на време: с катинара на страниците „Pins“ или „Profiles“. Колелото го пропуска, докато не го отключите.",
          L"На страницата „Profiles“ всеки профил може да използва основния скин, да е без скин или да има собствен, а също основната подредба или своя собствена (например колело за работа и въртележка за игри). Там можете и да обърнете посоката на превъртане."}},
        {L"Слоеве и котви",
         {L"Всеки профил е на някой слой, а колелото показва по един слой. Превъртането, Q и E минават през профилите на слоя; кликване с колелцето на мишката в центъра или клавишът R минава на следващия слой. Слоевете се създават, преименуват и подреждат на страницата „Profiles“, а слоят на всеки профил се избира в неговата карта.",
          L"„Anchor the layer“ кара колелото винаги да се отваря на един и същ слой (по подразбиране първия). „Anchor the profile“ кара всеки слой винаги да започва от един и същ профил: избрания в картата на слоя или първия му. Ако избраният профил или слой бъде изтрит, се използва първият. С двете котви колелото винаги започва от едно и също място."}},
        {L"Добавяне и подреждане",
         {L"На страницата „Pins“ изберете инсталирани приложения вдясно или използвайте File, Folder, Website, Group и Taskbar; бутонът \x2026 до тях добавя контейнери и хранилища. Можете и да пуснете файлове, преки пътища или връзки върху този прозорец.",
          L"В Explorer кликнете с десния бутон върху файл или папка и изберете „Add to " RT_NAME L"“ (в Windows 11 под „Show more options“). Десен клик върху бутон в лентата на задачите предлага същото.",
          L"Плъзгайте елементите в списъка, за да промените реда им. Пуснете елемент върху група, за да го сложите в нея, или върху друг профил горе, за да го преместите там; задръжте Ctrl, за да го копирате. Десният клик върху елемент дава същите възможности.",
          L"Групата показва елементите си, когато я посочите в колелото. Докато група е отворена вдясно, всичко, което добавяте, отива направо в нея.",
          L"Кликнете елемент, за да промените името, картинката му или начина, по който се стартира."}},
        {L"Връзки с услуги",
         {L"Страницата „Connectors“ свързва други услуги: Docker, GitHub, папки с проекти, игри, звукови изходи и n8n. Всяка е изключена, докато не я включите. Когато е изключена, елементите ѝ остават в списъка, но изчезват от колелото и програмата не се обръща към нея. Всеки раздел се свива, а „Collapse all“ горе вдясно свива всички.",
          L"Папка с проект се отваря във VS Code, в Explorer или в терминал. Игрите от Steam, Epic Games и GOG се стартират през своя launcher. Звуков изход става изходът по подразбиране с едно кликване, а „Next output“ превключва към следващия при всяко кликване. Работен поток на n8n се отваря, стартира (през своя webhook или форма) или се включва и изключва; ако последното му изпълнение е неуспешно, знакът му става червен.",
          L"На страницата „Pins“ бутонът \x2026 до „Taskbar“ показва какво предлагат: вашите Docker контейнери и Compose проекти или хранилищата ви в GitHub. Кликнете +, за да добавите някое от тях.",
          L"Контейнер в колелото се стартира или спира с едно кликване. На страницата „Connectors“ можете да изберете вместо това стартиране и отваряне на уеб страницата му, само стартиране или рестартиране. Работещите контейнери имат същия знак като работещите приложения, а в центъра пише какво ще направи кликването. Десен клик дава „Start“, „Stop“, „Restart“ и уеб страницата.",
          L"Ако Docker Desktop не работи, кликването първо го стартира и изчаква да е готов. Бележка от иконата в областта за уведомления казва кога контейнерът е стартиран или спрян.",
          L"Хранилището се отваря в GitHub: самото хранилище, версиите (releases), задачите (issues), заявките за промени (pull requests) или действията (actions), според избора на страницата „Connectors“ или за отделния елемент. С потребителско име се показват публичните хранилища, а с токен и частните. Токенът се пази шифрован за вашия акаунт в Windows."}},
        {L"Скинове и облик",
         {L"Скинът сменя целия облик: графика, движение, надписи и звуци. Изберете го на страницата „Skins“. „Import skin“ добавя файлове .rskin, а двоен клик върху такъв файл прави същото.",
          L"Под галерията оттенъкът, наситеността и яркостта настройват избрания скин. Кошчето върху карта премахва скин: добавените от вас отиват в кошчето на Windows, а останалите могат да бъдат върнати.",
          L"Анимиран фон зад колелото (дигитален дъжд, звезди, сняг и други) се включва и избира на страницата „Effects“.",
          L"Без скин страниците „Look“ и „Effects“ ви позволяват сами да оформите всичко, а страницата „Layout“ избира подредбата.",
          L"За да направите собствен скин, копирайте някой за редактиране на страницата „Skins“. Ръководството SKINS.md в папката на програмата обяснява всяка негова част."}},
        {L"Вашите данни",
         {L"Всичко се запазва автоматично. „General > Your data“ прави файл с резервно копие и го зарежда обратно.",
          L"„News“ проверява за нова версия, когато поискате. За премахване на програмата използвайте „Settings > Apps“ в Windows или Uninstall.exe в папката на програмата."}},
    };
  } else {
    parts = {
        {L"Opening it",
         {L"Press " + key + L" (you can choose another shortcut on the Shortcut page). The wheel opens at the mouse pointer; the Layout page can put it in the middle of the screen instead.",
          L"Tap the shortcut and the wheel stays open until you click something. Or hold it, flick the mouse toward an item and let go: that opens it right away. The Shortcut page has the other ways to open it.",
          L"Open it now (bottom left here) and the tray icon open it too."}},
        {L"Opening apps",
         {L"Point at an item, or just move the mouse toward it: the nearest one lights up. Click to open it.",
          L"With the keyboard: A and D (or the arrow keys) turn, W and S reach out and back in, Space or F opens, 1 to 9 open by number, Esc closes.",
          L"Hold Shift while opening, or click with the middle button, to start a new window even when the app is running already.",
          L"Running apps carry a mark. Point at one with several windows and they fan out, so you can pick the window you want.",
          L"Right-click an item for more: run as administrator, open the file location, unpin. The same menu switches profiles and skins."}},
        {L"Profiles",
         {L"Each profile is a wheel of its own. Turn the mouse wheel over the wheel, press Q and E, or click one of the profiles around the centre to switch.",
          L"Lock a profile you only need now and then: the padlock on the Pins or Profiles page. The wheel skips it until you unlock it.",
          L"On the Profiles page every profile can use the main skin, no skin, or one of its own, and the main arrangement or one of its own (a wheel for work, a carousel for games). The scrolling direction can be reversed there too."}},
        {L"Layers and anchors",
         {L"Every profile is on a layer, and the wheel shows one layer at a time. Scrolling, Q and E go through the profiles on it; a click of the mouse wheel on the centre, or R, moves to the next layer. Layers are made, renamed and ordered on the Profiles page, and each profile's card says which layer it is on.",
          L"Anchor the layer: the wheel always opens on the same layer (the first, unless you choose another). Anchor the profile: each layer always starts on the same profile, the one chosen on its card or its first. When the chosen one is deleted, the first is used. With both, the wheel always starts from the same place."}},
        {L"Adding and arranging",
         {L"On the Pins page, pick installed apps on the right, or use File, Folder, Website, Group and Taskbar; the \x2026 button beside them adds containers and repositories. Dropping files, shortcuts or links on this window adds them as well.",
          L"In Explorer, right-click a file or folder and choose Add to " RT_NAME L" (on Windows 11 under Show more options). Right-clicking a button on the taskbar offers the same.",
          L"Drag items in the list to change their order. Drop one on a group to put it inside, or on another profile at the top to move it there; hold Ctrl to copy instead. Right-click an item for the same choices.",
          L"A group shows its items when you point at it on the wheel. While a group is open on the right, everything you add goes straight into it.",
          L"Click an item to change its name, its picture, or how it starts."}},
        {L"Connectors",
         {L"The Connectors page links in other services: Docker, GitHub, project folders, games, sound outputs and n8n. Each one is off until you turn it on. Switched off, its pins stay in your list but leave the wheel, and nothing is asked of it. Every section folds away, and Collapse all at the top right folds them all.",
          L"A project folder opens in VS Code, Explorer or a terminal. Games from Steam, Epic Games and GOG start through their launcher. A sound output becomes the default with one click, and Next output moves on to the next one with every click. An n8n workflow opens, runs (through its webhook or form) or is switched on or off; when its last run failed, its mark turns red.",
          L"On the Pins page, the \x2026 button beside Taskbar lists what they offer: your Docker containers and Compose projects, or your GitHub repositories. Click + to add one.",
          L"A container on the wheel starts or stops with a click. The Connectors page can make a click start it and open its web page, only start it, or restart it instead. Running containers carry the same mark as running apps, and the centre says what a click will do. Right-click one for Start, Stop, Restart and its web page.",
          L"When Docker Desktop is not running, the click starts it first and waits until it is ready. A note from the tray icon says when a container has started or stopped.",
          L"A repository opens on GitHub: the repository itself, its releases, issues, pull requests or actions, as chosen on the Connectors page or for each pin. Your user name lists the public repositories; a token lists the private ones too, and is kept encrypted for your Windows account."}},
        {L"Skins and looks",
         {L"A skin replaces the whole look: artwork, motion, lettering and sounds. Choose one on the Skins page. Import skin adds .rskin files, and double-clicking one does the same.",
          L"Under the gallery, hue, saturation and brightness tune the skin you chose. The bin on a card removes a skin: the ones you added go to the recycle bin, the others can be brought back.",
          L"An animated background behind the wheel (digital rain, stars, snow and more) is switched on and chosen on the Effects page.",
          L"Without a skin, the Look and Effects pages shape everything yourself, and the Layout page chooses the arrangement.",
          L"To make your own skin, copy one to edit on the Skins page. The guide SKINS.md in the program folder explains every part of it."}},
        {L"Your data",
         {L"Everything is saved as you go. General > Your data makes a backup file and reads one back.",
          L"News looks for a newer version when you ask. To uninstall, use Settings > Apps in Windows, or Uninstall.exe in the program folder."}},
    };
  }
  for (auto& p : parts) {
    section(p.title.c_str());
    for (auto& l : p.lines) {
      ui.text(RectF::xywh(c_.x + 6, c_.y, 12, 20), L"\x2022", 13.f, ui.pal.accent, 600);
      para(l, 13.f, 400, 16);
    }
  }
}

// ---------------------------------------------------------------- about
void SettingsWindow::pageAbout(RectF) {
  c_.y += 6;
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 96);
    c_.y += 104;
    ui.card(r, 10);
    V2 c{r.l + 50, r.cy()};
    thumb(ui.id("aboutmark"), RectF::xywh(c.x - 30, c.y - 30, 60, 60), 2, [&] {
      for (int i = 0; i < 8; i++) {
        float a = i * kTau / 8;
        bool lit = i == 1;
        auto g = wedgeGeo(c, 10.f, lit ? 28.f : 26.f, a - kTau / 16, a + kTau / 16, 3.f, 2.5f);
        if (lit) {
          auto br = ui.p->linear({c.x, c.y - 28}, {c.x + 28, c.y}, {{0, Color::hex(0x2DD4FF)}, {1, Color::hex(0x805CFF)}});
          ui.p->fill(g.Get(), br.Get());
        } else {
          ui.p->fill(g.Get(), ui.pal.text.withA(0.30f));
        }
      }
    });
    ui.text(RectF(r.l + 96, r.t + 16, r.r - 16, r.t + 44), RT_NAME, 22.f, ui.pal.text, 600);
    ui.text(RectF(r.l + 96, r.t + 44, r.r - 16, r.t + 64), L"Version " + widen(RT_VERSION_STR), 13.f, ui.pal.dim);
    ui.text(RectF(r.l + 96, r.t + 64, r.r - 16, r.t + 84), L"Your apps in a wheel, one press away.", 13.f, ui.pal.dim);
  }

  section(L"Support", L"Questions, ideas and problems are all welcome.");
  {
    RectF r = RectF::xywh(c_.x, c_.y, c_.w, 84);
    c_.y += 88;
    ui.card(r, 8);
    ui.glyph(RectF(r.l + 14, r.t, r.l + 50, r.b), L"\xE715", 20.f, ui.pal.accent);
    float bw = 136;
    RectF copy(r.r - 16 - bw, r.cy() - 17, r.r - 16, r.cy() + 17), mail(copy.l - 8 - bw, copy.t, copy.l - 8, copy.b);
    bool narrow = mail.l < r.l + 300;
    if (narrow) mail = copy;
    ui.text(RectF(r.l + 60, r.t + 14, mail.l - 12, r.t + 36), kSupportName, 14.f, ui.pal.text, 600);
    ui.text(RectF(r.l + 60, r.t + 36, mail.l - 12, r.t + 56), kSupportMail, 13.f, ui.pal.text);
    ui.text(RectF(r.l + 60, r.t + 56, mail.l - 12, r.b - 8), L"Please say which version you have: " + widen(RT_VERSION_STR) + L".", 12.f, ui.pal.dim);
    if (ui.button(ui.id("mailto"), mail, L"Write an email", Btn::Accent, L"\xE715")) {
      std::wstring to = std::wstring(L"mailto:") + kSupportMail + L"?subject=" RT_NAME L" " + widen(RT_VERSION_STR);
      for (size_t at; (at = to.find(L' ')) != std::wstring::npos;) to.replace(at, 1, L"%20");
      ShellExecuteW(hwnd_, nullptr, to.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (!narrow && ui.button(ui.id("mailcopy"), copy, L"Copy address", Btn::Standard, L"\xE8C8")) {
      copyText(hwnd_, kSupportMail);
      say(L"Address copied");
    }
  }

  section(L"This copy");
  {
    std::wstring prog = dirName(modulePath());
    RectF r = row(L"Program folder", prog.c_str(), 110);
    if (ui.button(ui.id("openprog"), r, L"Open")) ShellExecuteW(hwnd_, nullptr, prog.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    std::wstring data = dataDir();
    RectF d = row(L"Settings folder", data.c_str(), 110);
    if (ui.button(ui.id("opendata"), d, L"Open")) ShellExecuteW(hwnd_, nullptr, data.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
  c_.y += 10;
  para(L"Made with Direct2D and DirectComposition, with nothing else to install. It only goes online when you ask: for the logo of a website you add, or to look for an update.", 12.f);
}

}  // namespace rt
