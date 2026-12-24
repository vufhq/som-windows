#pragma once
#include <string>
#include <string_view>

// Automatic updates. som reads a small manifest (latest.json, written by build.ps1 next to the
// installer) and, when it names a newer version, downloads that installer in the background and
// checks its SHA-256. A verified installer runs silently when som quits, or right away (and then
// reopens som) from "Restart to update".
//
// The manifest is https://som.vufh.dev/desktop/latest.json; SOM_UPDATE_URL points at another one.
// Builds that were not installed by the installer (a build\Release folder) only check when
// SOM_UPDATE_URL is set, so a development build never installs over itself.
namespace som::update {

enum class State { Idle, Checking, UpToDate, Downloading, Ready, Failed };

struct Manifest {
  std::string version, url, sha256, notes;
};

// False unless the manifest names a version, an https installer URL (or http on this machine, for
// testing) and a 64-digit SHA-256.
bool ParseManifest(std::string_view json, Manifest& out);
// Like strcmp, over dotted numeric versions: "0.10.0" is newer than "0.9.2".
int CompareVersions(std::string_view a, std::string_view b);
std::string Sha256Hex(const std::string& data);

// Clears installers left by earlier updates and, when `automatic`, schedules the first check
// shortly after launch (then one every few hours). Turning `automatic` off leaves manual checks.
void Init(bool automatic);
// Turns background checks on or off while running (Settings), keeping any downloaded installer.
void SetAutomatic(bool automatic);
// Whether this build can update itself at all (see above).
bool Available();
// Starts any scheduled check; call once per frame.
void Tick();
// Checks now. A manual check reports "up to date" and failures; automatic ones stay quiet.
void Check(bool manual);

State GetState();
bool LastCheckManual();
// Seconds since the state last changed.
double StateAge();
const std::string& AvailableVersion();

// Asks the installer that runs at exit to reopen som afterwards; the caller then closes the window.
void RelaunchAfterInstall();
// Called from shutdown: starts the verified installer, if one is ready.
void RunPendingInstaller();

} // namespace som::update
