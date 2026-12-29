// The launcher's picture import page (dreamcomp docs/FRONTEND.md): the player chooses a picture,
// a size and what part of it to use; the port turns the result into files on the memory card.
#pragma once

#include <string>
#include <vector>

#include "dreamcomp/card.h"
#include "dreamcomp/picture.h"

namespace dreamcomp {

struct PictureImport {
    const char* label = "Pictures";  // the launcher's entry and the page's heading
    const char* one = "picture";     // what one of them is called in a sentence
    struct Size {
        const char* name;
        unsigned width, height;
    };
    std::vector<Size> sizes;
    const char* saved = "";  // where it is in the game (plain text), shown after saving

    struct Item {
        std::string file;  // on the card
        unsigned size = 0;
        std::string name;
        unsigned blocks = 0;
        Picture picture;
        bool own = false;  // made in the game: shown, not offered for removal
    };
    // What the card holds.
    std::vector<Item> (*list)(const CardImage& card) = nullptr;
    // The finished file for a picture of exactly that size, alpha 128 and up = shown.
    std::vector<std::uint8_t> (*make)(unsigned size, const Picture& picture, const std::string& name) = nullptr;
    // Puts it on the card, or says in a sentence why not (card unchanged).
    bool (*add)(CardImage& card, unsigned size, const std::vector<std::uint8_t>& file, std::string* error) = nullptr;
};

}  // namespace dreamcomp
