// Vitox 0.5.0.65 (user request): where games are installed - the console (DevelopmentFiles) or a USB drive - and moving
// installed games between the two.
//
// On a USB drive everything of Vitox is below one folder, so the user's other files are never touched:
//   <drive>\Vitox\games\<TITLE_ID>            the game, played in place (no copy on the console)
//   <drive>\Vitox\dlc\<TITLE_ID>\<content>    its DLC
//   <drive>\Vitox\license\<TITLE_ID>          a copy of its license, so that the drive works on another Xbox too
//   <drive>\Vitox\.work                       an unfinished installation / move (removed the next time)
// Saves, trophies, artwork and settings stay on the console. Homebrew apps stay on the console too.
//
// Setting: LocalState\vitox-library.txt game_storage=console | usb:<volume serial, hex> (absent = not asked yet). The
// serial identifies the drive whatever its letter is.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vitox::storage {

struct Drive {
    std::wstring root;       // "E:\"
    std::wstring name;       // display name ("USB Drive (E:)")
    std::wstring file_system; // "NTFS", "exFAT", ... (may be empty)
    uint32_t serial = 0;
    uint64_t free_bytes = 0, total_bytes = 0;
    std::wstring vitox() const { return root + L"Vitox"; }
};

// The connected USB drives. refresh() asks Windows (worker threads only: it blocks) and gives the core the list of
// drives that hold games; drives() is the last result.
void refresh();
std::vector<Drive> drives();
uint64_t drives_version(); // changes when a drive appears / disappears
std::wstring unreadable();  // 0.6.0.7: name of a connected drive the console cannot open (no readable file system); empty = none

// ---- the setting ----
bool chosen();                   // the user was asked (first start, or the first start after this update)
bool usb();                      // games go to a USB drive
void set_console();
void set_usb(const Drive &d);
std::wstring setting_text();     // vitox-library.txt value
void set_from_text(const std::wstring &v);
// the chosen drive when it is connected
bool chosen_drive(Drive &out);

// Creates <drive>\Vitox\games and checks that a file can be written, read back and deleted. Empty = usable, else the
// reason for the user.
std::wstring prepare(const Drive &d);

// free space of the volume that holds `path`; false when unknown
bool free_space(const std::wstring &path, uint64_t &free_bytes);

// ---- moving games ----
struct MoveItem {
    std::string title_id;
    std::wstring title;
    std::wstring from;       // the game's folder now
    uint64_t bytes = 0;      // game + DLC (filled by Mover::measure)
    bool selected = true;
    bool done = false, ok = false;
    std::wstring result;
};
enum class MovePhase : int { Measuring, Ready, Moving, Done };
struct MoveSnapshot {
    MovePhase phase = MovePhase::Measuring;
    uint64_t version = 0;
    std::vector<MoveItem> items;
    uint64_t done_bytes = 0, total_bytes = 0; // copy + read-back check
    int active = -1;
    std::wstring current;
    bool cancelling = false, cancelled = false;
    unsigned moved = 0, failed = 0;
};

// Moves games one at a time: copy into .work on the target, read every file back from the drive and compare its
// checksum, rename into place, and only then delete the original. Stopping at any moment leaves each game complete in
// one of the two places.
class Mover {
public:
    Mover(std::wstring dev_root, bool to_usb, Drive drive, std::vector<MoveItem> items); // starts measuring
    ~Mover();
    void toggle(size_t i);
    void start();
    void cancel();
    bool busy() const;
    bool poll(uint64_t have, MoveSnapshot &out);
    bool to_usb() const;
    const Drive &drive() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vitox::storage
