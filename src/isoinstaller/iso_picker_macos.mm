// macos: the ISO file dialog of the installer (larecomp_iso_installer.cpp declares PickIsoFileMacOS).

#if defined(__APPLE__)

#import <AppKit/AppKit.h>

#include <filesystem>

namespace larecomp {

std::filesystem::path PickIsoFileMacOS() {
  __block std::filesystem::path picked;
  void (^pick)(void) = ^{
    @autoreleasepool {
      NSOpenPanel* panel = [NSOpenPanel openPanel];
      panel.title = @"Select Midnight Club: Los Angeles Complete Edition Xbox 360 ISO";
      panel.canChooseFiles = YES;
      panel.canChooseDirectories = NO;
      panel.allowsMultipleSelection = NO;
      if ([panel runModal] == NSModalResponseOK && panel.URLs.count > 0) {
        picked = std::filesystem::path(panel.URLs[0].fileSystemRepresentation);
      }
    }
  };
  if ([NSThread isMainThread]) {
    pick();
  } else {
    dispatch_sync(dispatch_get_main_queue(), pick);
  }
  return picked;
}

}  // namespace larecomp

#endif
