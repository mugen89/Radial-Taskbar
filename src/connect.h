// Connectors: things from other services that can be pinned: Docker containers, GitHub repositories, project folders,
// games, sound outputs and n8n workflows. Every question to a service is asked on a worker thread; nothing here ever
// holds up the wheel. Every connector is off until the person turns it on.
#pragma once
#include "common.h"
#include "config.h"

namespace rt {

// ---------------------------------------------------------------- the connectors
enum class Svc { Docker, Github, Folders, Games, Sound, N8n, Count };
constexpr int kSvcCount = (int)Svc::Count;
struct ServiceInfo {
  const char* id;         // as pins and the settings file name it
  const wchar_t* title;   // "Docker"
  const wchar_t* list;    // its entry under "...": "Docker containers"
  const wchar_t* search;  // "Search containers"
  const wchar_t* glyph;   // Segoe Fluent Icons
};
const ServiceInfo& serviceInfo(Svc s);
Svc serviceOf(const std::string& id);  // Svc::Count for one nobody knows
bool& serviceSwitch(Connectors& c, Svc s);
inline bool serviceOn(const Connectors& c, Svc s) { return serviceSwitch(const_cast<Connectors&>(c), s); }

// ---------------------------------------------------------------- Docker
// A pin for a container keeps the container's name as its target, a pin for a whole Compose project "compose:<name>".
// Docker is reached through Docker Desktop's pipe (or the address set on the Connectors page), so no console opens.
namespace docker {
struct Container {
  std::string id;
  std::wstring name, image, state, status;
  std::wstring project, service;  // Compose labels
  std::vector<int> ports;         // published on this PC, TCP
  double created = 0;
  bool running() const { return state == L"running" || state == L"restarting"; }
};
struct Listing {
  bool ok = false;                // Docker answered
  std::wstring err;               // why not, in plain words
  std::vector<Container> list;
};
Listing list(const std::wstring& host);  // blocking
bool act(const std::wstring& host, const std::string& id, const char* verb, std::wstring& err);  // "start", "stop", "restart"
std::vector<const Container*> targets(const Listing& l, const std::wstring& target);  // oldest first
std::wstring pageOf(const Container& c);  // its web page, when it publishes a port that looks like one
std::wstring pageOf(const std::vector<const Container*>& ts);  // a project's: the one named after it first
std::wstring displayName(const Container& c);
std::wstring desktopExe();                // Docker Desktop, when it is installed
// for the checks
std::wstring endpointFor(const std::wstring& setting);  // "\\.\pipe\x" or "http://host:port"; empty when unusable
bool parseList(const std::string& json, std::vector<Container>& out);
int unchunk(std::string_view in, std::string& out);    // 1 complete, 0 not yet, -1 broken
int parseHttp(const std::string& raw, bool eof, int& status, std::string& body);  // the same
}  // namespace docker

// ---------------------------------------------------------------- GitHub
// A pin keeps "owner/name". Opening it needs no network: only the list on the Pins page asks GitHub.
namespace github {
struct Repo {
  std::wstring full, desc, lang;
  bool priv = false, fork = false, archived = false;
};
struct Listing {
  bool ok = false;
  std::wstring err, login;
  std::vector<Repo> list;
};
Listing list(const std::string& token, const std::wstring& user);  // blocking; a token lists private ones too
bool whoAmI(const std::string& token, std::wstring& login, std::wstring& err);
std::wstring urlFor(const std::wstring& full, RepoOpens what);  // empty when `full` is not owner/name
bool validFull(const std::wstring& full);
bool validUser(const std::wstring& user);
bool validToken(const std::string& token);
bool parseRepos(const std::string& json, std::vector<Repo>& out);
}  // namespace github

// ---------------------------------------------------------------- project folders
// A pin keeps the folder's path. Only the folders inside the chosen ones are listed; nothing is read inside them but
// the names of a few files that may hold the project's own logo.
namespace folders {
struct Folder {
  std::wstring path, name, root;
  bool git = false;
};
std::vector<Folder> list(const std::vector<std::wstring>& roots, std::wstring& err);
std::wstring codeExe();                 // VS Code, when it is installed
std::wstring terminalExe();             // Windows Terminal, when it is there
std::wstring projectPicture(const std::wstring& folder);  // a logo or icon the project carries, if any
bool open(const std::wstring& folder, FolderOpens how, std::wstring& err);
}  // namespace folders

// ---------------------------------------------------------------- games
// A pin keeps "steam:<app id>", "epic:<namespace>:<item>:<app name>" or "gog:<game id>". Only what the launchers
// themselves keep on this PC is read; a click goes through the launcher.
namespace games {
struct Game {
  std::wstring key, name, launcher;  // launcher: "Steam", "Epic Games", "GOG"
  std::wstring picture;              // a cover or an icon to give the pin
};
std::vector<Game> list(const Connectors& c, std::wstring& err);
bool launch(const std::wstring& key, std::wstring& err);
// for the checks
std::vector<std::wstring> steamLibraries(const std::string& libraryfoldersVdf);
bool steamGame(const std::string& acf, Game& out);   // the key and name from an appmanifest
bool epicGame(const std::string& item, Game& out);   // from a launcher manifest
std::vector<Game> steamGames(const std::wstring& steamPath);
std::vector<Game> epicGames(const std::wstring& manifestFolder);
}  // namespace games

// ---------------------------------------------------------------- sound output
// A pin keeps a device id, or "next": one item that moves the sound on to the next output.
namespace sound {
struct Device {
  std::wstring id, name, icon;
  bool current = false;              // the default output now
};
std::vector<Device> outputs(std::wstring& err);       // COM must be initialised on this thread
bool use(const std::wstring& id, std::wstring& err);  // the default output for everything (calls too) from now on
bool useFor(const std::wstring& id, int role, std::wstring& err);  // for one role: 0 console, 1 multimedia, 2 calls
std::wstring defaultFor(int role);                    // the output Windows uses for that role now
std::wstring after(const std::vector<Device>& list);  // the one after the output in use
}  // namespace sound

// ---------------------------------------------------------------- n8n
// A pin keeps the workflow's id. The API key is made in n8n under Settings > n8n API.
namespace n8n {
struct Workflow {
  std::string id;
  std::wstring name;
  bool active = false;
  std::wstring trigger, path, method;  // trigger: "webhook" or "form" when it can be started from outside
  std::vector<std::wstring> tags;
};
struct Listing {
  bool ok = false;
  std::wstring err;
  std::vector<Workflow> list;
};
Listing list(const std::wstring& base, const std::string& key);
bool check(const std::wstring& base, const std::string& key, std::wstring& err);
bool setActive(const std::wstring& base, const std::string& key, const std::string& id, bool on, std::wstring& err);
std::wstring lastRun(const std::wstring& base, const std::string& key, const std::string& id);  // "success", "error" ...
bool parseWorkflows(const std::string& json, std::vector<Workflow>& out, std::string& next);
std::wstring parseLastRun(const std::string& json);
std::wstring editorUrl(const std::wstring& base, const std::string& id);
std::wstring runsUrl(const std::wstring& base, const std::string& id);
std::wstring startUrl(const std::wstring& base, const Workflow& w);  // its webhook or form; empty when it has none
bool validBase(const std::wstring& base);
bool validId(const std::string& id);
bool validKey(const std::string& key);
}  // namespace n8n

// Secrets are kept encrypted for this Windows account: another account, or a copy on another PC, cannot read them.
std::string protectSecret(const std::string& plain);
bool unprotectSecret(const std::string& stored, std::string& plain);

// ---------------------------------------------------------------- pinning
struct ServiceItem {  // one line of a service's list on the Pins page
  std::string service;
  std::wstring target, name, sub, find;  // find: lower case words to search
  std::wstring page;                     // docker: its web page. n8n: the address of n8n
  std::wstring picture;                  // given to the pin when it is added
  bool running = false, project = false, priv = false;
};
std::vector<ServiceItem> dockerItems(const docker::Listing& l);
std::vector<ServiceItem> githubItems(const github::Listing& l);
std::vector<ServiceItem> folderItems(const std::vector<folders::Folder>& l);
std::vector<ServiceItem> gameItems(const std::vector<games::Game>& l);
std::vector<ServiceItem> soundItems(const std::vector<sound::Device>& l);
std::vector<ServiceItem> n8nItems(const n8n::Listing& l, const std::wstring& base);
Pin servicePin(const ServiceItem& it);
std::wstring serviceTitle(const std::string& service);   // "Docker", "GitHub" ...
std::wstring serviceSubtitle(const Pin& p);              // a second line for the Pins page
std::wstring serviceSub(const Pin& p, const Connectors& c);  // the second line on the wheel, before anything is known
std::wstring serviceIconFile(const Pin& p);              // the picture a pin has without one of its own
DockerClick dockerClickFor(const Pin& p, const Connectors& c);
RepoOpens repoOpensFor(const Pin& p, const Connectors& c);
FolderOpens folderOpensFor(const Pin& p, const Connectors& c);
N8nClick n8nClickFor(const Pin& p, const Connectors& c);
extern const char* const kDockerVerbs[4];                 // what Pin::action says for each DockerClick
extern const char* const kRepoVerbs[5];                   // ... each RepoOpens
extern const char* const kFolderVerbs[3];                 // ... each FolderOpens
extern const char* const kN8nVerbs[2];                    // ... each N8nClick

// ---------------------------------------------------------------- what runs, for the wheel
// Asked when the wheel opens, only of connectors that are on and have pins in the profile shown.
struct ServiceStates {
  double at = 0;
  bool docker = false, sound = false, n8n = false;  // which ones were asked
  docker::Listing containers;
  std::vector<sound::Device> outputs;
  std::wstring soundErr;
  n8n::Listing flows;
  std::map<std::string, std::wstring> lastRuns;     // workflow id: how its last run ended
};
bool wantsStates(const Connectors& c, const std::vector<Pin>& pins);
// Posts a ServiceStates* (delete it) to `notify`. Asks nothing while an earlier question is still out.
void askStates(const Connectors& c, const std::vector<Pin>& pins, HWND notify, UINT msg);
struct PinState {
  bool known = false;   // the service said something about it
  bool on = false;      // running, in use, active: carries the running mark
  bool alert = false;   // something went wrong: the mark turns red
  std::wstring sub;     // the second line
};
PinState serviceState(const Pin& p, const ServiceStates& s, const Connectors& c);

// ---------------------------------------------------------------- clicking
// How it went, posted to the window given to serviceReplyTo; lParam is a ServiceNote* to delete.
struct ServiceNote {
  std::wstring title, text;
  bool error = false;
  std::string service;
};
void serviceReplyTo(HWND h, UINT msg);
void serviceTell(const std::string& service, const std::wstring& title, const std::wstring& text, bool error);
// verb: empty for what a click does, or one of serviceVerbs. False when the pin cannot be opened (its connector is off,
// or it does not say what it is).
bool launchService(const Pin& pin, const Connectors& c, const std::string& verb = {});
struct ServiceVerb {
  std::wstring label;
  std::string verb;
  bool enabled = true, preferred = false;
};
std::vector<ServiceVerb> serviceVerbs(const Pin& p, const Connectors& c, const ServiceStates* known);  // its right-click menu

}  // namespace rt
