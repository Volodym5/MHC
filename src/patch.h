#pragma once
#include <cstdint>
#include <vector>

// Applies the four Mega Hack byte patches to the DLL image.
// Returns how many of the four patterns matched (Python logged "n/4 patches applied").
int ApplyDllPatches(std::vector<uint8_t>& data);

// Total number of signatures ApplyDllPatches looks for.
int DllPatchCount();

// Equivalent of json.loads -> set ["id"] -> json.dumps(indent="\t").
// Leaves the data untouched if it is not valid JSON.
void PatchModJson(std::vector<uint8_t>& data);
