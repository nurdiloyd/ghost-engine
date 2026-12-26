#pragma once

#include "Contexts/Editor/Builder/IconFile.h"

#include <cstdint>
#include <string>
#include <vector>

// The mark of a dev export: a plain red ribbon that says DEV, across the lower
// right corner of a picture. It is the engine's own and the same on every
// game, so it is in no game's style (the user's word, 2026-12-26). A dev export
// lays it over the game's icon by itself, unless the project gives its dev
// export an icon of its own (ExportSettings); `add_dev_ribbon` lays it over any
// other picture, a store's icon or a cover.
//
// The ribbon is a drawing (BandFile), one straight band
// that runs off both its sides; its angle, size and place are worked out here.
//
// Threading: any thread; it keeps nothing and logs nothing.
class DevRibbon
{
public:
    // What an editor carries for it, in its Resources: the band, and its own
    // icon, which a game that names none wears.
    static constexpr const char* BandFile = "ghost-engine-source/assets/export/dev-ribbon.png";
    static constexpr const char* EngineIconFile = "ghost-engine-source/assets/export/GhostEngine.ico";

    // Lays the ribbon over `picture`, across the corner of what is drawn of
    // it: an icon with a clear margin has it on the icon and not on the
    // margin. A square one, an icon, has a larger one for its size than a
    // cover. False with the reason when the ribbon cannot be read.
    static bool LayOver(IconFile::Picture& picture, std::string& outReason);

    // The icon with the ribbon over each of its pictures. One kept in a form
    // IconFile does not read is left out; false when that is all of them.
    static bool MarkIcon(const std::vector<uint8_t>& icon, std::vector<uint8_t>& outIcon, std::string& outReason);

    // Reads the picture at `path`, a PNG or a JPEG, or an icon, and writes it
    // with the ribbon to `outPath`: a PNG, or an icon for an icon. Both are
    // UTF-8.
    static bool MarkFile(const std::string& path, const std::string& outPath, std::string& outReason);
};
