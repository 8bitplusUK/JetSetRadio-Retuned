// The player's own pictures as graffiti (docs/GAME-INTERNALS.md "The player's own graffiti").
#pragma once
#include "dreamcomp/picture_import.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace dream { class Memory; }

const dreamcomp::PictureImport& graffiti_import();

// The graffiti chosen from the memory card, also after a restart: the save only holds "number 0" for one of those.
// Which file it was goes into the settings file (`card_graffiti`), under the fingerprint of the save it belongs to, so
// the save stays the game's own and another save or a new game is not touched. GAME-INTERNALS, the same section.
struct CardGraffiti {
    void chosen(dream::Memory& m, std::uint32_t mask);    // the game has put one from the card in place
    void saving(dream::Memory& m);                        // the save, scrambled as it goes to the card
    void loading(dream::Memory& m, std::uint32_t save);   // the same, as it came from the card
    // The textures are about to be made from the pictures in memory. Returns the ones put back (mask): theirs from
    // before have to go first, those of the game's own artwork have another format.
    std::uint32_t textures(dream::Memory& m, std::uint32_t mask);

private:
    std::array<std::uint32_t, 3> now_{}, wanted_{};  // by size: the file's fingerprint, 0 = none
};
