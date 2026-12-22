#pragma once
// Online garage: a separate start of the game for System Link play, with every car and upgrade unlocked and its own
// save folder, so the career save is never touched. See online_garage.cpp.

#include <filesystem>

namespace larecomp {

// Called first thing in OnConfigurePaths, before the config and the saves are read: when the previous run asked
// for the online garage (marker file next to the executable, used once), points `user_data_root` at the online
// save folder, filling it from the career save the first time.
void OnlineGarageConfigurePaths(std::filesystem::path& user_data_root);

// This run is the online garage.
bool OnlineGarageActive();

// Ends this run and starts the game again: in the online garage (to_online) or in the career.
[[noreturn]] void OnlineGarageRestart(bool to_online);

}  // namespace larecomp
