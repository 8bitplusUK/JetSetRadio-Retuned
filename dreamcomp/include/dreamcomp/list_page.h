// A list the port shows in the in-game menu's own style (dreamcomp): a heading, rows with a help
// text, and Back. The game's code asks (a hook replaced one of its screens) and reads the answer
// later, on the guest thread; with PortInfo::pause_in_menu the game is held while the list is up.
#pragma once

#include <string>
#include <vector>

namespace dreamcomp::frontend {

struct ListPage {
    struct Row {
        std::string id;      // what list_answer() gives when it is picked; [A-Za-z0-9_-]
        std::string title;
        std::string button;  // the word on the row's right, e.g. "Open"
        std::string help;    // RML
        bool on = true;      // false: greyed out
    };
    std::string heading;
    std::vector<Row> rows;
};

// Guest thread. Without a menu (headless, no frontend) the answer is "closed" at once.
void show_list(ListPage page);
// True once per list: `id` is the picked row, or empty when the list was closed.
bool list_answer(std::string& id);

}  // namespace dreamcomp::frontend
