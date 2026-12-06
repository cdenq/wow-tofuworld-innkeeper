/* Tofu Worldview: Kreemo's menu tree, read from a YAML file (tofu_innkeeper_menu.yml). Only standard headers here, so the parser builds and tests without the core. The format is the A.R.T.H.A.S menu format (mod-pocket-portal) plus a long form for page text, vendor buttons, and hide distances; it is described at the top of conf/tofu_innkeeper_menu.yml.dist. */

#ifndef TOFU_INNKEEPER_MENU_H
#define TOFU_INNKEEPER_MENU_H

#include <cstdint>
#include <functional>
#include <istream>
#include <string>
#include <vector>

namespace TofuInnkeeperMenu
{
    constexpr std::uint32_t ICON_PAGE = 0;          // GOSSIP_ICON_CHAT, white chat bubble: default for a page
    constexpr std::uint32_t ICON_VENDOR = 1;        // GOSSIP_ICON_VENDOR, brown bag: default for a vendor button
    constexpr std::uint32_t ICON_TELEPORT = 2;      // GOSSIP_ICON_TAXI, flight marker: default for a teleport
    constexpr std::uint32_t MAX_ICON = 20;          // GOSSIP_ICON_CHAT_20; 14 and 15 are invalid
    constexpr std::size_t MAX_ROOT_BUTTONS = 29;    // GOSSIP_MAX_MENU_ITEMS minus the three stock buttons (trick or treat, bind, vendor)
    constexpr std::size_t MAX_PAGE_BUTTONS = 31;    // GOSSIP_MAX_MENU_ITEMS minus Back
    constexpr std::size_t MAX_NODES = 99;           // one text ID per entry: TextIdBase + 1 to TextIdBase + 99; the root page uses TextIdBase

    enum class Kind
    {
        Page,                                       // opens a page with its text, its buttons, and Back
        Teleport,                                   // teleports the player and closes the menu
        Vendor                                      // opens an npc_vendor list in Kreemo's vendor window and closes the menu
    };

    struct Node
    {
        std::string label;
        std::string path;                           // labels from the root joined with " > ", for log lines
        std::string text;                           // page paragraph; empty means the label is shown
        std::uint32_t icon = ICON_PAGE;
        std::int32_t parent = -1;                   // -1 means the root page
        Kind kind = Kind::Page;
        std::uint32_t mapId = 0;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float o = 0.0f;
        float hideWithin = 0.0f;                    // yards; 0 means always shown (teleports only)
        std::uint32_t vendorEntry = 0;              // npc_vendor entry (vendor buttons only)
        std::vector<std::uint32_t> children;        // node indexes in file order
    };

    struct Tree
    {
        std::vector<Node> nodes;
        std::vector<std::uint32_t> rootChildren;
    };

    // Checks x, y, z, o of a teleport; the game passes Acore::IsValidMapCoord. The map ID is checked by Player::TeleportTo at click time, because the map store is not loaded when the file is first read.
    using CoordCheck = std::function<bool(float, float, float, float)>;

    // Parses the YAML text into tree. Returns false and sets error when the file cannot be used at all (bad YAML, wrong top-level type); bad entries are skipped with one line each in warnings.
    bool Parse(std::istream& in, Tree& tree, std::vector<std::string>& warnings, std::string& error, CoordCheck const& coordCheck);
}

#endif
