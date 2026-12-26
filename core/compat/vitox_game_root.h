// Vitox 0.5.0.65: games installed on a USB drive are played from it, without a copy on the console. For the running title
// only, the guest folders ux0:app/<TITLE_ID> (= app0:) and ux0:addcont/<id> (= addcont0:) resolve to host folders outside
// the vita-fs; everything else (saves, trophies, other titles) stays in the vita-fs. Read by the guarded substitution of
// vita3k/io/src/device.cpp construct_emulated_path(), the one place that builds host paths. Unset = upstream behaviour.
// Set before the guest starts and cleared after its threads are gone (no locking on the read side).
#pragma once

#include <filesystem>
#include <string>

// guest: the ux0-relative folder, '/' separators, no trailing one ("app/PCSX00000"); an empty host leaves it unmapped
void vitox_add_game_root(const std::string &guest, const std::filesystem::path &host);
void vitox_clear_game_roots();
// ux0-relative path -> host path; false = not redirected
bool vitox_map_game_path(const std::string &ux0_path, std::filesystem::path &out);
