// Connectors: things from other services that can be pinned, such as Docker containers and GitHub repositories.
// Every question to a service is asked on a worker thread; nothing here ever holds up the wheel.
#pragma once
#include "common.h"
#include "config.h"

namespace rt {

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

// Secrets are kept encrypted for this Windows account: another account, or a copy on another PC, cannot read them.
std::string protectSecret(const std::string& plain);
bool unprotectSecret(const std::string& stored, std::string& plain);

// ---------------------------------------------------------------- pinning
struct ServiceItem {  // one line of a service's list on the Pins page
  std::string service;
  std::wstring target, name, sub, find;  // find: lower case words to search
  std::wstring page;                     // docker: its web page
  bool running = false, project = false, priv = false;
};
std::vector<ServiceItem> dockerItems(const docker::Listing& l);
std::vector<ServiceItem> githubItems(const github::Listing& l);
Pin servicePin(const ServiceItem& it);
std::wstring serviceTitle(const std::string& service);   // "Docker", "GitHub"
std::wstring serviceSubtitle(const Pin& p);              // a second line for the Pins page
std::wstring serviceIconFile(const Pin& p);              // the picture a pin has without one of its own
DockerClick dockerClickFor(const Pin& p, const Connectors& c);
RepoOpens repoOpensFor(const Pin& p, const Connectors& c);
extern const char* const kDockerVerbs[4];                 // what Pin::action says for each DockerClick
extern const char* const kRepoVerbs[5];                   // and for each RepoOpens

// ---------------------------------------------------------------- clicking
// How it went, posted to the window given to serviceReplyTo; lParam is a ServiceNote* to delete.
struct ServiceNote {
  std::wstring title, text;
  bool error = false;
};
void serviceReplyTo(HWND h, UINT msg);
// verb: empty for what a click does; for Docker also "start", "stop", "restart" or "page", for GitHub a kRepoVerbs entry.
// False when the pin cannot be opened (its connector is off, or it does not say what it is).
bool launchService(const Pin& pin, const Connectors& c, const std::string& verb = {});

// ---------------------------------------------------------------- what runs, for the wheel
struct DockerStates {
  uint32_t serial = 0;
  double at = 0;
  docker::Listing l;
};
// Posts a DockerStates* (delete it) to `notify`. Asks nothing while an earlier question is still out.
void askDockerStates(const std::wstring& host, HWND notify, UINT msg, uint32_t serial);
bool wantsDockerStates(const Connectors& c, const std::vector<Pin>& pins);

}  // namespace rt
