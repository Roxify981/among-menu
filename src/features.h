#pragma once
#include <string>
#include <vector>
#include <functional>

enum ItemKind { K_TOGGLE, K_ACTION, K_PICK, K_TEXT };

struct Item {
    std::string cat, name;
    ItemKind kind = K_ACTION;
    bool *flag = nullptr;                              // K_TOGGLE
    std::function<void()> act;                         // K_ACTION
    std::function<void(const std::string &)> actText;  // K_TEXT
    std::vector<std::string> opts;                     // K_PICK
    int sel = 0;                                       // K_PICK
    std::function<void()> refresh;                     // K_PICK: rebuild opts before showing
    std::function<void(int)> onPick;                   // K_PICK: selection changed
};

std::vector<Item> &am_items();
void am_init();                       // build the feature list (call once)
void am_tick();                       // call every frame on the main thread
const std::string &am_status();       // last status line for the UI
