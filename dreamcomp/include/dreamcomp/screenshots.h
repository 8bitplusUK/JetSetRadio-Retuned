// Where the player's screenshots go (dreamcomp): the setting `screenshot_folder`, or Pictures\<title of the port>.
#pragma once

#include <ctime>
#include <filesystem>
#include <string>

namespace dreamcomp::screenshots {

// Pictures\<title> of this user; the settings' folder with "screenshots" added where there is no such thing.
std::filesystem::path default_folder(const std::string& title, const std::filesystem::path& settings_dir);
// Exists (made if need be) and a file can be written there.
bool usable(const std::filesystem::path& folder);
// "Photo 2026-12-30 17.05.09.png", with " (2)" and so on when there is one already.
std::filesystem::path new_file(const std::filesystem::path& folder, const std::string& kind, const std::tm& now);

}  // namespace dreamcomp::screenshots
