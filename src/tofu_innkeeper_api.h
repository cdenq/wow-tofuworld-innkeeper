/* Tofu Worldview: read-only access to Kreemo's loaded menu for other modules (mod-forever-journal's Server tab). Include it with __has_include("tofu_innkeeper_api.h"), so a module still builds without mod-tofu-innkeeper. Nothing here changes Kreemo. */

#ifndef TOFU_INNKEEPER_API_H
#define TOFU_INNKEEPER_API_H

#include "tofu_innkeeper_menu.h"

#include <cstdint>
#include <memory>

namespace TofuInnkeeper
{
    struct MenuSnapshot
    {
        std::uint32_t generation = 0;                               // goes up by one at every load (startup and each .reload config), also when a broken file kept the previous menu; 0 before the first load
        std::shared_ptr<TofuInnkeeperMenu::Tree const> tree;       // the menu as Kreemo shows it; null before the first load. Immutable: a reload replaces it, so a copy held here stays valid and unchanged
    };

    // The menu Kreemo shows now. Safe from any thread; cheap (copies one shared pointer under a mutex). Page texts are as written in the file: $B, $n, $c, and $r are not filled in.
    MenuSnapshot GetMenuSnapshot();
}

#endif
