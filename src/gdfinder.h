#pragma once
#include <filesystem>

// Locates a Geometry Dash install (Steam libraries first, then a bounded drive
// scan, then the folder containing this executable). Returns geode/mods when it
// exists, otherwise the GD root folder.
std::filesystem::path FindGdFolder();
