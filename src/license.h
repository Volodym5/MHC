#pragma once
#include <string>

// Writes %LOCALAPPDATA%\absolllute.megahack\license exactly like the Python build.
// Returns false and fills err on failure.
bool WriteLicenseFile(std::wstring& err);
