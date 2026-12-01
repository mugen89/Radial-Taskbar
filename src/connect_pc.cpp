// Connectors for this PC itself: project folders, games and sound outputs. Nothing here goes online.
#include <mmdeviceapi.h>
#include <propsys.h>

#include "connect.h"
#include "json.h"
#include "shellutil.h"

namespace rt {

namespace {
// A program is started through the same worker as every pin, so a slow one never holds anything up.
void run(const std::wstring& exe, const std::wstring& args, const std::wstring& dir) {
  Pin p;
  p.kind = Pin::Kind::File;
  p.target = exe;
  p.args = args;
  p.workDir = dir;
  launchPin(p);
}

void openAddress(const std::wstring& url) {
  Pin p;
  p.kind = Pin::Kind::Url;
  p.target = url;
  launchPin(p);
}

std::wstring firstThere(std::initializer_list<const wchar_t*> paths) {
  for (auto* p : paths) {
    std::wstring f = expandEnv(p);
    if (fileExists(f)) return f;
  }
  return {};
}

std::wstring regText(HKEY root, const wchar_t* key, const wchar_t* value) {
  wchar_t buf[1024];
  DWORD cb = sizeof buf;
  if (RegGetValueW(root, key, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &cb) != ERROR_SUCCESS) return {};
  buf[1023] = 0;
  return buf;
}

std::string slurp(const std::wstring& path, size_t limit = 4u << 20) {
  std::string s;
  if (!readFile(path, s) || s.size() > limit) s.clear();
  return s;
}

// ---------------------------------------------------------------- Valve's KeyValues text (.vdf, .acf)
// "key" "value" pairs and "key" { ... } blocks. Keys are compared without case, so they are kept in lower case.
struct Vdf {
  std::string_view t;
  size_t i = 0;
  void skip() {
    while (i < t.size()) {
      if (isspace((unsigned char)t[i])) i++;
      else if (t.compare(i, 2, "//") == 0) {
        while (i < t.size() && t[i] != '\n') i++;
      } else break;
    }
  }
  bool token(std::string& out) {
    out.clear();
    if (i >= t.size()) return false;
    if (t[i] == '"') {
      for (i++; i < t.size() && t[i] != '"'; i++) {
        if (t[i] == '\\' && i + 1 < t.size()) {
          char e = t[++i];
          out += e == 'n' ? '\n' : e == 't' ? '\t' : e;
        } else {
          out += t[i];
        }
        if (out.size() > 4096) return false;
      }
      if (i >= t.size()) return false;
      i++;
      return true;
    }
    while (i < t.size() && !isspace((unsigned char)t[i]) && t[i] != '{' && t[i] != '}' && t[i] != '"') out += t[i++];
    return !out.empty();
  }
  bool block(Json& o, int depth) {
    o = Json::object();
    for (;;) {
      skip();
      if (i >= t.size()) return depth == 0;
      if (t[i] == '}') {
        i++;
        return depth > 0;
      }
      std::string key;
      if (!token(key)) return false;
      for (auto& ch : key) ch = (char)tolower((unsigned char)ch);
      skip();
      Json v;
      if (i < t.size() && t[i] == '{') {
        i++;
        if (depth > 16 || !block(v, depth + 1)) return false;
      } else {
        std::string s;
        if (!token(s)) return false;
        v = Json(s);
      }
      if (!o.find(key)) o.set(key, std::move(v));
    }
  }
};

bool parseVdf(std::string_view text, Json& out) {
  Vdf v{text};
  return v.block(out, 0);
}

bool safeName(const std::string& s) {  // what goes into a launch address
  if (s.empty() || s.size() > 100) return false;
  for (unsigned char ch : s)
    if (!isalnum(ch) && ch != '-' && ch != '_' && ch != '.') return false;
  return true;
}

// ---------------------------------------------------------------- sound
const PROPERTYKEY kFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
const PROPERTYKEY kIconPath = {{0x259abffc, 0x50a7, 0x47ce, {0xaf, 0x08, 0x68, 0xc9, 0xa7, 0xd7, 0x33, 0x66}}, 12};

// How Windows' own Sound settings choose the default output. Not in the SDK, unchanged since Windows 7; only the
// position of SetDefaultEndpoint in the table matters, so the methods before it are placeholders.
struct IPolicyConfig : IUnknown {
  virtual HRESULT STDMETHODCALLTYPE GetMixFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat() = 0;
  virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod() = 0;
  virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod() = 0;
  virtual HRESULT STDMETHODCALLTYPE GetShareMode() = 0;
  virtual HRESULT STDMETHODCALLTYPE SetShareMode() = 0;
  virtual HRESULT STDMETHODCALLTYPE GetPropertyValue() = 0;
  virtual HRESULT STDMETHODCALLTYPE SetPropertyValue() = 0;
  virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR id, ERole role) = 0;
  virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR id, INT visible) = 0;
};
const CLSID kPolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
const IID kIPolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};

std::wstring textOf(IPropertyStore* ps, const PROPERTYKEY& k) {
  PROPVARIANT v;
  PropVariantInit(&v);
  std::wstring s;
  if (SUCCEEDED(ps->GetValue(k, &v)) && v.vt == VT_LPWSTR && v.pwszVal) s = v.pwszVal;
  PropVariantClear(&v);
  return s;
}
}  // namespace

// ================================================================ project folders
namespace folders {

std::vector<Folder> list(const std::vector<std::wstring>& roots, std::wstring& err) {
  std::vector<Folder> out;
  int missing = 0;
  for (auto& root : roots) {
    std::wstring r = expandEnv(trim(root));
    while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(joinPath(r, L"*").c_str(), FindExInfoBasic, &fd, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) {
      missing++;
      continue;
    }
    std::wstring label = fileName(r).empty() ? r : fileName(r);
    do {
      std::wstring n = fd.cFileName;
      if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
      if (n == L"." || n == L".." || n[0] == L'.' || n[0] == L'$' || n == L"node_modules") continue;
      Folder f;
      f.path = joinPath(r, n);
      f.name = n;
      f.root = label;
      f.git = dirExists(joinPath(f.path, L".git")) || fileExists(joinPath(f.path, L".git"));
      out.push_back(std::move(f));
    } while (out.size() < 3000 && FindNextFileW(h, &fd));
    FindClose(h);
  }
  if (roots.empty()) err = L"Choose the folder your projects are in, under Connectors > Project folders.";
  else if (missing == (int)roots.size()) err = roots.size() == 1 ? L"That folder cannot be found any more." : L"Those folders cannot be found any more.";
  std::stable_sort(out.begin(), out.end(), [](const Folder& a, const Folder& b) { return toLower(a.name) < toLower(b.name); });
  return out;
}

std::wstring codeExe() {
  static const std::wstring found = firstThere({L"%LOCALAPPDATA%\\Programs\\Microsoft VS Code\\Code.exe", L"%ProgramFiles%\\Microsoft VS Code\\Code.exe",
                                                L"%ProgramFiles(x86)%\\Microsoft VS Code\\Code.exe"});
  return found;
}

std::wstring terminalExe() {
  static const std::wstring found = firstThere({L"%LOCALAPPDATA%\\Microsoft\\WindowsApps\\wt.exe"});
  return found;
}

std::wstring projectPicture(const std::wstring& folder) {
  for (const wchar_t* name : {L"icon.png", L"logo.png", L"favicon.ico", L"favicon.png", L"icon.ico", L"app.ico", L"res\\app.ico", L"assets\\icon.png",
                              L"assets\\logo.png", L"public\\favicon.ico", L"public\\logo192.png", L"public\\favicon.png", L"static\\favicon.ico",
                              L"src\\assets\\logo.png", L"images\\logo.png", L"docs\\logo.png"}) {
    std::wstring f = joinPath(folder, name);
    if (fileExists(f)) return f;
  }
  return {};
}

bool open(const std::wstring& folder, FolderOpens how, std::wstring& err) {
  if (!dirExists(folder)) {
    err = L"That folder is not there any more.";
    return false;
  }
  std::wstring q = L"\"" + folder + L"\"";
  if (how == FolderOpens::Code && !codeExe().empty()) {
    run(codeExe(), q, folder);
  } else if (how == FolderOpens::Terminal) {
    if (!terminalExe().empty()) run(terminalExe(), L"-d " + q, folder);
    else run(expandEnv(L"%WINDIR%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe"), L"-NoExit", folder);
  } else {
    if (how == FolderOpens::Code) serviceTell("folders", fileName(folder), L"VS Code is not installed, so it opened in Explorer.", false);
    Pin p;
    p.kind = Pin::Kind::File;
    p.target = folder;
    p.folder = true;
    launchPin(p);
  }
  return true;
}
}  // namespace folders

// ================================================================ games
namespace games {

std::vector<std::wstring> steamLibraries(const std::string& vdf) {
  std::vector<std::wstring> out;
  Json j;
  if (!parseVdf(vdf, j)) return out;
  const Json* root = j.find("libraryfolders");
  if (!root || !root->isObj()) return out;
  for (auto& kv : root->o) {
    // now { "path" "..." } per library; long ago "1" "D:\\SteamLibrary"
    std::string path = kv.second.isObj() ? kv.second.str("path") : kv.second.t == Json::T::Str && !kv.first.empty() && isdigit((unsigned char)kv.first[0]) ? kv.second.s : std::string();
    if (!path.empty()) out.push_back(widen(path));
  }
  return out;
}

bool steamGame(const std::string& acf, Game& out) {
  Json j;
  if (!parseVdf(acf, j)) return false;
  const Json* a = j.find("appstate");
  if (!a || !a->isObj()) return false;
  std::string id = a->str("appid"), name = a->str("name");
  long flags = strtol(a->str("stateflags", "0").c_str(), nullptr, 10);
  if (id.empty() || !std::all_of(id.begin(), id.end(), [](char ch) { return ch >= '0' && ch <= '9'; }) || name.empty() || !(flags & 4)) return false;
  std::wstring n = widen(name), low = toLower(n);
  // Steam's own tools are no games
  if (id == "228980" || low.find(L"redistributable") != std::wstring::npos || low.rfind(L"proton", 0) == 0 || low.rfind(L"steam linux runtime", 0) == 0 ||
      low.rfind(L"steamworks", 0) == 0)
    return false;
  out.key = L"steam:" + widen(id);
  out.name = n;
  out.launcher = L"Steam";
  return true;
}

std::vector<Game> steamGames(const std::wstring& steam) {
  std::vector<Game> out;
  std::vector<std::wstring> libs = steamLibraries(slurp(joinPath(steam, L"steamapps\\libraryfolders.vdf")));
  if (std::find_if(libs.begin(), libs.end(), [&](const std::wstring& l) { return toLower(l) == toLower(steam); }) == libs.end()) libs.insert(libs.begin(), steam);
  std::wstring cache = joinPath(steam, L"appcache\\librarycache");
  for (auto& lib : libs) {
    std::wstring apps = joinPath(lib, L"steamapps");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(joinPath(apps, L"appmanifest_*.acf").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) continue;
    do {
      Game g;
      if (!steamGame(slurp(joinPath(apps, fd.cFileName), 1u << 20), g)) continue;
      if (std::any_of(out.begin(), out.end(), [&](const Game& o) { return o.key == g.key; })) continue;
      std::wstring id = g.key.substr(6);
      // the cover the Steam library shows, where this Steam keeps it
      for (std::wstring c : {joinPath(cache, id + L"_library_600x900.jpg"), joinPath(cache, id + L"\\library_600x900.jpg"), joinPath(cache, id + L"_header.jpg"),
                             joinPath(cache, id + L"\\header.jpg"), joinPath(cache, id + L"_icon.jpg")})
        if (g.picture.empty() && fileExists(c)) g.picture = c;
      if (g.picture.empty()) {  // newer Steams keep it one folder deeper
        WIN32_FIND_DATAW sd;
        HANDLE s = FindFirstFileExW(joinPath(cache, id + L"\\*").c_str(), FindExInfoBasic, &sd, FindExSearchLimitToDirectories, nullptr, 0);
        if (s != INVALID_HANDLE_VALUE) {
          do {
            std::wstring c = joinPath(joinPath(joinPath(cache, id), sd.cFileName), L"library_600x900.jpg");
            if (sd.cFileName[0] != L'.' && fileExists(c)) g.picture = c;
          } while (g.picture.empty() && FindNextFileW(s, &sd));
          FindClose(s);
        }
      }
      out.push_back(std::move(g));
    } while (out.size() < 2000 && FindNextFileW(h, &fd));
    FindClose(h);
  }
  return out;
}

bool epicGame(const std::string& item, Game& out) {
  Json j;
  if (!Json::parse(item, j) || !j.isObj() || j.flag("bIsIncompleteInstall", false)) return false;
  if (auto cats = j.find("AppCategories"); cats && cats->isArr()) {
    bool game = false;
    for (auto& c : cats->a) game |= c.t == Json::T::Str && c.s == "games";
    if (!game) return false;  // engines and plugins come from the launcher too
  }
  std::string ns = j.str("CatalogNamespace"), cat = j.str("CatalogItemId"), app = j.str("AppName");
  std::wstring name = trim(widen(j.str("DisplayName")));
  if (!safeName(ns) || !safeName(cat) || !safeName(app) || name.empty()) return false;
  out.key = L"epic:" + widen(ns) + L":" + widen(cat) + L":" + widen(app);
  out.name = name;
  out.launcher = L"Epic Games";
  std::wstring exe = joinPath(widen(j.str("InstallLocation")), widen(j.str("LaunchExecutable")));
  if (!j.str("InstallLocation").empty() && fileExt(exe) == L".exe" && fileExists(exe)) out.picture = exe;  // the game's own icon
  return true;
}

std::vector<Game> epicGames(const std::wstring& folder) {
  std::vector<Game> out;
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW(joinPath(folder, L"*.item").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    Game g;
    if (epicGame(slurp(joinPath(folder, fd.cFileName), 1u << 20), g)) out.push_back(std::move(g));
  } while (out.size() < 2000 && FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

static std::vector<Game> gogGames() {
  std::vector<Game> out;
  const wchar_t* base = L"SOFTWARE\\WOW6432Node\\GOG.com\\Games";
  HKEY k;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, base, 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
  wchar_t sub[128];
  for (DWORD i = 0; out.size() < 2000; i++) {
    DWORD n = 128;
    if (RegEnumKeyExW(k, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
    std::wstring key = std::wstring(base) + L"\\" + sub, id = sub;
    if (!std::all_of(id.begin(), id.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; }) || !regText(HKEY_LOCAL_MACHINE, key.c_str(), L"dependsOn").empty()) continue;  // DLCs depend on a game
    Game g;
    g.key = L"gog:" + id;
    g.name = trim(regText(HKEY_LOCAL_MACHINE, key.c_str(), L"gameName"));
    g.launcher = L"GOG";
    std::wstring path = regText(HKEY_LOCAL_MACHINE, key.c_str(), L"path"), exe = regText(HKEY_LOCAL_MACHINE, key.c_str(), L"exe");
    std::wstring ico = joinPath(path, L"goggame-" + id + L".ico");
    g.picture = !path.empty() && fileExists(ico) ? ico : fileExists(exe) ? exe : std::wstring();
    if (!g.name.empty()) out.push_back(std::move(g));
  }
  RegCloseKey(k);
  return out;
}

std::vector<Game> list(const Connectors& c, std::wstring& err) {
  std::vector<Game> out;
  auto add = [&](std::vector<Game> more) { out.insert(out.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end())); };
  if (c.steam) {
    std::wstring steam = regText(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    for (auto& ch : steam)
      if (ch == L'/') ch = L'\\';
    if (!steam.empty()) add(steamGames(steam));
  }
  if (c.epic) add(epicGames(expandEnv(L"%ProgramData%\\Epic\\EpicGamesLauncher\\Data\\Manifests")));
  if (c.gog) add(gogGames());
  if (out.empty())
    err = !c.steam && !c.epic && !c.gog ? L"Choose a launcher to list games from, under Connectors > Games." : L"No games were found from Steam, Epic Games or GOG on this PC.";
  std::stable_sort(out.begin(), out.end(), [](const Game& a, const Game& b) { return toLower(a.name) < toLower(b.name); });
  return out;
}

bool launch(const std::wstring& key, std::wstring& err) {
  if (key.rfind(L"steam:", 0) == 0) {
    std::wstring id = key.substr(6);
    if (id.empty() || !std::all_of(id.begin(), id.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; })) return false;
    openAddress(L"steam://rungameid/" + id);
    return true;
  }
  if (key.rfind(L"epic:", 0) == 0) {
    std::string rest = narrow(key.substr(5));
    size_t a = rest.find(':'), b = a == std::string::npos ? a : rest.find(':', a + 1);
    if (b == std::string::npos || !safeName(rest.substr(0, a)) || !safeName(rest.substr(a + 1, b - a - 1)) || !safeName(rest.substr(b + 1))) return false;
    openAddress(L"com.epicgames.launcher://apps/" + widen(rest.substr(0, a)) + L"%3A" + widen(rest.substr(a + 1, b - a - 1)) + L"%3A" + widen(rest.substr(b + 1)) +
                L"?action=launch&silent=true");
    return true;
  }
  if (key.rfind(L"gog:", 0) == 0) {
    std::wstring id = key.substr(4), reg = L"SOFTWARE\\WOW6432Node\\GOG.com\\Games\\" + id;
    if (id.empty() || !std::all_of(id.begin(), id.end(), [](wchar_t ch) { return ch >= L'0' && ch <= L'9'; })) return false;
    std::wstring path = regText(HKEY_LOCAL_MACHINE, reg.c_str(), L"path"), exe = regText(HKEY_LOCAL_MACHINE, reg.c_str(), L"exe");
    std::wstring galaxy = regText(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\GalaxyClient\\paths", L"client");
    if (!galaxy.empty() && fileExists(joinPath(galaxy, L"GalaxyClient.exe")) && !path.empty()) {
      run(joinPath(galaxy, L"GalaxyClient.exe"), L"/command=runGame /gameId=" + id + L" /path=\"" + path + L"\"", galaxy);
      return true;
    }
    if (fileExists(exe)) {
      run(exe, regText(HKEY_LOCAL_MACHINE, reg.c_str(), L"launchParam"), path.empty() ? dirName(exe) : path);
      return true;
    }
    err = L"GOG does not know where this game is any more.";
    return false;
  }
  return false;
}
}  // namespace games

// ================================================================ sound output
namespace sound {

std::vector<Device> outputs(std::wstring& err) {
  std::vector<Device> out;
  ComPtr<IMMDeviceEnumerator> en;
  if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), (void**)en.GetAddressOf()))) {
    err = L"Windows' sound devices cannot be asked.";
    return out;
  }
  std::wstring now;
  ComPtr<IMMDevice> def;
  if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eMultimedia, &def))) {
    LPWSTR id = nullptr;
    if (SUCCEEDED(def->GetId(&id)) && id) now = id;
    CoTaskMemFree(id);
  }
  ComPtr<IMMDeviceCollection> all;
  UINT n = 0;
  if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)) || FAILED(all->GetCount(&n))) {
    err = L"Windows' sound devices cannot be asked.";
    return out;
  }
  for (UINT i = 0; i < n && i < 64; i++) {
    ComPtr<IMMDevice> d;
    ComPtr<IPropertyStore> ps;
    LPWSTR id = nullptr;
    if (FAILED(all->Item(i, &d)) || FAILED(d->GetId(&id)) || !id) continue;
    Device dev;
    dev.id = id;
    CoTaskMemFree(id);
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
      dev.name = textOf(ps.Get(), kFriendlyName);
      dev.icon = textOf(ps.Get(), kIconPath);
    }
    if (dev.name.empty()) dev.name = L"Sound output " + std::to_wstring(i + 1);
    dev.current = dev.id == now;
    out.push_back(std::move(dev));
  }
  if (out.empty()) err = L"No sound output is connected.";
  return out;
}

bool useFor(const std::wstring& id, int role, std::wstring& err) {
  ComPtr<IPolicyConfig> pc;
  HRESULT hr = CoCreateInstance(kPolicyConfigClient, nullptr, CLSCTX_ALL, kIPolicyConfig, (void**)pc.GetAddressOf());
  if (FAILED(hr) || !pc) {
    err = L"this version of Windows does not allow it.";
    return false;
  }
  hr = pc->SetDefaultEndpoint(id.c_str(), (ERole)clampi(role, 0, 2));
  if (FAILED(hr)) {
    wchar_t b[32];
    swprintf(b, 32, L"error %08lX", (unsigned long)hr);
    err = b;
    return false;
  }
  return true;
}

bool use(const std::wstring& id, std::wstring& err) {
  for (int role : {eConsole, eMultimedia, eCommunications})
    if (!useFor(id, role, err)) return false;
  return true;
}

std::wstring defaultFor(int role) {
  ComPtr<IMMDeviceEnumerator> en;
  ComPtr<IMMDevice> d;
  std::wstring out;
  if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IMMDeviceEnumerator), (void**)en.GetAddressOf())) &&
      SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, (ERole)clampi(role, 0, 2), &d))) {
    LPWSTR id = nullptr;
    if (SUCCEEDED(d->GetId(&id)) && id) out = id;
    CoTaskMemFree(id);
  }
  return out;
}

std::wstring after(const std::vector<Device>& list) {
  if (list.empty()) return {};
  for (size_t i = 0; i < list.size(); i++)
    if (list[i].current) return list[(i + 1) % list.size()].id;
  return list[0].id;
}
}  // namespace sound

}  // namespace rt
