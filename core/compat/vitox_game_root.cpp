// Vitox 0.5.0.65 - see vitox_game_root.h.
#include "vitox_game_root.h"

#include <atomic>
#include <cctype>
#include <vector>

namespace {
struct Map {
    std::string guest;
    std::filesystem::path host;
};
std::vector<Map> g_maps;
std::atomic<bool> g_set{ false };

bool same_prefix(const std::string &path, const std::string &prefix) {
    if (path.size() < prefix.size() || (path.size() > prefix.size() && path[prefix.size()] != '/' && path[prefix.size()] != '\\'))
        return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        const char a = path[i] == '\\' ? '/' : static_cast<char>(tolower(static_cast<unsigned char>(path[i])));
        if (a != static_cast<char>(tolower(static_cast<unsigned char>(prefix[i]))))
            return false;
    }
    return true;
}
} // namespace

void vitox_add_game_root(const std::string &guest, const std::filesystem::path &host) {
    if (guest.empty() || host.empty())
        return;
    if (!g_set)
        g_maps.clear(); // the previous session's (see vitox_clear_game_roots)
    g_maps.push_back({ guest, host });
    g_set = true;
}

void vitox_clear_game_roots() {
    g_set = false; // the list itself stays until the next session: a guest thread that did not stop may still read it
}

bool vitox_map_game_path(const std::string &ux0_path, std::filesystem::path &out) {
    if (!g_set)
        return false;
    for (const Map &m : g_maps) {
        if (!same_prefix(ux0_path, m.guest))
            continue;
        std::string rest = ux0_path.substr(m.guest.size());
        while (!rest.empty() && (rest[0] == '/' || rest[0] == '\\'))
            rest.erase(0, 1);
        out = m.host;
        if (!rest.empty())
            out /= std::filesystem::path(reinterpret_cast<const char8_t *>(rest.c_str()));
        return true;
    }
    return false;
}
