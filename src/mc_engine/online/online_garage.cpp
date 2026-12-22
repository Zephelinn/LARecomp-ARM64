// Online garage: SYSTEM LINK > ONLINE GARAGE starts the game again with every car and upgrade unlocked and a save
// folder of its own; SYSTEM LINK > CAREER goes back.
//
// The unlocks are MCLA's dev switches (unlockvehicles, unlockperfupgrades, unlockparts, unlockcustomization,
// unlockperformance; hooks/dev_options.cpp), which the game reads once while it loads -- so they need a fresh start,
// and they never go near the career save: the online garage runs on <user data>-online (e.g.
// files/larecomp-online on Android) instead of <user data>. The first time, that folder is filled with a copy of the
// career's (profile and saves, not the cache), so the online garage starts from the career's cars, current car and
// progress, with everything unlocked on top. From then on the two saves go their own ways: what is bought, tuned or
// painted in the online garage is saved there and is there again next time.
//
// The choice travels as a one-shot marker file next to the executable (online_garage.next), read and deleted at the
// next start, so starting the app normally is always the career.

#include "online_garage.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <system_error>
#include <thread>

#include <rex/filesystem.h>

#include "larecomp_log.h"

#if defined(__ANDROID__)
#include <SDL3/SDL.h>
#include <jni.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#else
#include <unistd.h>
#endif

namespace larecomp {
namespace {

namespace fs = std::filesystem;

std::atomic<bool> g_active{false};

fs::path MarkerPath() { return rex::filesystem::GetExecutableFolder() / "online_garage.next"; }

// A profile folder (16 hex digits, e.g. B13EBABEBABEBABE) with something in it: a save to start from.
bool HasProfile(const fs::path& root) {
  std::error_code ec;
  if (!fs::is_directory(root, ec)) return false;
  for (const auto& e : fs::directory_iterator(root, ec)) {
    const std::string name = e.path().filename().string();
    if (e.is_directory(ec) && name.size() == 16 &&
        name.find_first_not_of("0123456789ABCDEFabcdef") == std::string::npos &&
        !fs::is_empty(e.path(), ec))
      return true;
  }
  return false;
}

// The career's folder into the online one, without the cache (shaders and pipelines are shared through cache_root,
// which stays the career's).
bool CopyCareer(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  fs::create_directories(to, ec);
  for (const auto& e : fs::directory_iterator(from, ec)) {
    if (e.path().filename() == "cache") continue;
    fs::copy(e.path(), to / e.path().filename(),
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
    if (ec) {
      std::fprintf(stderr, "[online-garage] copying %s failed: %s\n", e.path().string().c_str(),
                   ec.message().c_str());
      return false;
    }
  }
  return true;
}

#if defined(__ANDROID__)
// LarecompActivity.restartApp: starts the activity again and ends this process.
void CallActivityRestart() {
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) return;
  jclass type = env->GetObjectClass(activity);
  if (jmethodID id = env->GetMethodID(type, "restartApp", "()V")) env->CallVoidMethod(activity, id);
  if (env->ExceptionCheck()) env->ExceptionClear();
  env->DeleteLocalRef(type);
  env->DeleteLocalRef(activity);
}
#endif

}  // namespace

void OnlineGarageConfigurePaths(fs::path& user_data_root) {
  std::error_code ec;
  const fs::path marker = MarkerPath();
  if (!fs::exists(marker, ec)) return;
  fs::remove(marker, ec);  // once: a normal start after this one is the career again

  fs::path career = user_data_root;
  if (career.filename().empty()) career = career.parent_path();  // a trailing separator
  const fs::path online = career.parent_path() / (career.filename().string() + "-online");
  if (!HasProfile(online)) {
    if (HasProfile(career) && CopyCareer(career, online)) {
      std::fprintf(stderr, "[online-garage] first start: career save copied to %s\n", online.string().c_str());
    } else {
      fs::create_directories(online, ec);
      std::fprintf(stderr, "[online-garage] first start without a career save: new profile in %s\n",
                   online.string().c_str());
    }
  }
  user_data_root = online;
  g_active.store(true);
  std::fprintf(stderr, "[online-garage] this run is the online garage (saves in %s)\n", online.string().c_str());
}

bool OnlineGarageActive() { return g_active.load(); }

void OnlineGarageRestart(bool to_online) {
  std::error_code ec;
  if (to_online) {
    if (FILE* f = std::fopen(MarkerPath().string().c_str(), "w")) {
      std::fputs("1\n", f);
      std::fclose(f);
    }
  } else {
    fs::remove(MarkerPath(), ec);
  }
  LARECOMP_APP_INFO("[online-garage] starting again in the {}", to_online ? "online garage" : "career");
  std::fflush(stdout);
  std::fflush(stderr);

#if defined(__ANDROID__)
  CallActivityRestart();
  std::this_thread::sleep_for(std::chrono::seconds(3));
#elif defined(__APPLE__)
  char self[4096];
  uint32_t size = sizeof(self);
  if (_NSGetExecutablePath(self, &size) == 0) {
    char* argv[] = {self, nullptr};
    execv(self, argv);
  }
#elif defined(_WIN32)
  wchar_t self[MAX_PATH];
  if (GetModuleFileNameW(nullptr, self, MAX_PATH)) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(self, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
    }
  }
#else
  char self[4096];
  const ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
  if (n > 0) {
    self[n] = 0;
    char* argv[] = {self, nullptr};
    execv(self, argv);
  }
#endif
  std::_Exit(0);
}

}  // namespace larecomp
