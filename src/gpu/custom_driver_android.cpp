// android: a custom Vulkan driver for the Plume renderer (a Mesa Turnip build), loaded through adrenotools.
//
// Phones like the Galaxy S22+ ship an old Qualcomm driver (Adreno 730, 0615.98, Vulkan 1.1) on which every guest
// pipeline fails to create (VK_ERROR_UNKNOWN). A driver package put in <files>/drivers/ -- the .so and, if there
// is one, its meta.json ("libraryName") -- is copied into the app's private storage (dlopen refuses shared storage)
// and handed to Plume's volk as its vkGetInstanceProcAddr (plume_custom_vk_loader, a weak symbol Plume checks).
// mcla_gpu_driver: "auto" (default) uses a package when there is one, "system" never does.

#if defined(__ANDROID__)

#include <dlfcn.h>
#include <sys/stat.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <adrenotools/driver.h>
#include <vulkan/vulkan_core.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(mcla_gpu_driver, "auto", "MCLA/GPU",
                      "Vulkan driver for the Plume renderer on Android: auto = a driver package in "
                      "<files>/drivers (e.g. Turnip) when there is one, system = the phone's own driver. "
                      "Read at start.");

namespace {

namespace fs = std::filesystem;

// "libraryName" from meta.json, else the first .so in the folder.
std::string DriverLibrary(const fs::path& dir) {
  std::ifstream meta(dir / "meta.json");
  std::string text((std::istreambuf_iterator<char>(meta)), std::istreambuf_iterator<char>());
  const size_t key = text.find("\"libraryName\"");
  if (key != std::string::npos) {
    const size_t a = text.find('"', text.find(':', key) + 1);
    const size_t b = a == std::string::npos ? a : text.find('"', a + 1);
    if (b != std::string::npos) return text.substr(a + 1, b - a - 1);
  }
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec))
    if (e.path().extension() == ".so") return e.path().filename().string();
  return {};
}

// The folder this library was loaded from: the APK's extracted native libraries, where the adrenotools hooks are.
std::string NativeLibraryDir() {
  Dl_info info{};
  if (!dladdr(reinterpret_cast<void*>(&NativeLibraryDir), &info) || !info.dli_fname) return {};
  return fs::path(info.dli_fname).parent_path().string() + "/";
}

// /storage/emulated/0/Android/data/<package>/files -> /data/data/<package>/files/gpu_driver/
fs::path PrivateDriverDir(const fs::path& external) {
  const std::string s = external.string();
  const std::string marker = "/Android/data/";
  const size_t m = s.find(marker);
  if (m == std::string::npos) return {};
  const size_t start = m + marker.size();
  const std::string package = s.substr(start, s.find('/', start) - start);
  return fs::path("/data/data") / package / "files" / "gpu_driver";
}

PFN_vkGetInstanceProcAddr Load() {
  const std::string mode = REXCVAR_GET(mcla_gpu_driver);
  if (mode == "system") return nullptr;
  const fs::path external = rex::filesystem::GetExecutableFolder() / "drivers";
  std::error_code ec;
  if (!fs::is_directory(external, ec)) return nullptr;
  const std::string name = DriverLibrary(external);
  if (name.empty()) {
    REXLOG_WARN("[gpu] driver package: no driver library in {}", external.string());
    return nullptr;
  }
  const fs::path dest_dir = PrivateDriverDir(rex::filesystem::GetExecutableFolder());
  if (dest_dir.empty()) return nullptr;
  fs::create_directories(dest_dir, ec);
  const fs::path src = external / name;
  const fs::path dst = dest_dir / name;
  if (!fs::exists(dst, ec) || fs::file_size(dst, ec) != fs::file_size(src, ec)) {
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      REXLOG_ERROR("[gpu] driver package: copying {} failed: {}", src.string(), ec.message());
      return nullptr;
    }
    chmod(dst.c_str(), 0755);
  }
  const std::string hooks = NativeLibraryDir();
  const std::string driver_dir = dest_dir.string() + "/";
  void* handle = adrenotools_open_libvulkan(RTLD_NOW, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, hooks.c_str(),
                                            driver_dir.c_str(), name.c_str(), nullptr, nullptr);
  if (!handle) {
    REXLOG_ERROR("[gpu] driver package: adrenotools could not open {} (hooks in {})", dst.string(), hooks);
    return nullptr;
  }
  auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(handle, "vkGetInstanceProcAddr"));
  if (!gipa) {
    REXLOG_ERROR("[gpu] driver package: {} has no vkGetInstanceProcAddr", name);
    return nullptr;
  }
  REXLOG_INFO("[gpu] driver package: {} loaded through adrenotools (mcla_gpu_driver = system for the phone's own)",
              name);
  return gipa;
}

}  // namespace

extern "C" PFN_vkGetInstanceProcAddr plume_custom_vk_loader() {
  static PFN_vkGetInstanceProcAddr gipa = Load();
  return gipa;
}

#endif  // __ANDROID__
