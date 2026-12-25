/*
 * wow-tofuworld-innkeeper (deployed as mod-tofu-innkeeper)
 *
 * Kreemo <Innkeeper>, creature entry 900003, ScriptName npc_tofu_innkeeper.
 * Root page: the greeting, the stock innkeeper buttons (bind hearthstone, vendor when the creature has npc_vendor rows, Hallow's End trick-or-treat), then the menu buttons.
 * Menu buttons come from the YAML file tofu_innkeeper_menu.yml in configs/modules (conf key TofuInnkeeper.MenuFile; format at the top of conf/tofu_innkeeper_menu.yml.dist), in file order.
 * A teleport button closes the menu and teleports the player; it is hidden from players already within hide_within yards of the destination, and from Exiled characters (mod-challenge-modes, asked through mod-pocket-portal) when it leads to GM Island.
 * A vendor button opens an npc_vendor list (a multivendor list, which needs no creature_template row) in Kreemo's own vendor window, with his Repair buttons; it is hidden while that list has no items.
 * The conf and the menu file are read at startup and on .reload config, so menus change live without a rebuild or restart. If the menu file is missing or broken at a reload, the previous menu stays.
 * Page text is pushed to the client with SMSG_NPC_TEXT_UPDATE right before each menu is sent, which overwrites the client's cached copy of that text ID, so players never need to delete their Cache folder.
 */

#include "Config.h"
#include "Creature.h"
#include "CreatureScript.h"
#include "GameEventMgr.h"
#include "GridDefines.h"
#include "Log.h"
#include "NPCHandler.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "ScriptedGossip.h"
#include "WorldPacket.h"
#include "WorldScript.h"
#include "WorldSession.h"

#include "tofu_innkeeper_api.h"
#include "tofu_innkeeper_menu.h"

#if __has_include("pocketportal.h")
#include "pocketportal.h"
#define TOFU_HAS_POCKET_PORTAL
#endif

#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace TofuInnkeeper
{
    using TofuInnkeeperMenu::Kind;
    using TofuInnkeeperMenu::Node;

    // Stock innkeeper values, from the core's npc_innkeeper script and stock gossip menus.
    constexpr uint32 SPELL_TRICK = 24714;
    constexpr uint32 SPELL_TREAT = 24715;
    constexpr uint32 SPELL_TRICKED_OR_TREATED = 24755;
    constexpr uint16 EVENT_HALLOWS_END = 12;
    constexpr uint32 STOCK_INN_MENU = 9733;     // option 1: "Make this inn your home.", option 2: "Let me browse your goods."
    constexpr uint32 STOCK_INN_OPTION_BIND = 1;
    constexpr uint32 STOCK_INN_OPTION_VENDOR = 2;
    constexpr uint32 STOCK_EVENT_MENU = 342;    // option 0: Hallow's End "Trick or Treat!"

    // Gossip action values. Menu buttons use ACTION_NODE_BASE + node index.
    constexpr uint32 ACTION_BIND = 1;
    constexpr uint32 ACTION_VENDOR = 2;
    constexpr uint32 ACTION_TRICK = 3;
    constexpr uint32 ACTION_ROOT = 4;
    constexpr uint32 ACTION_NODE_BASE = 100;

    constexpr char const* OLD_KEY_PREFIX = "TofuInnkeeper.Menu.";  // menus before 2026-12-06; now ignored

    // Conf values and the menu tree, replaced as a whole at every load.
    struct State
    {
        uint32 generation = 0;
        bool enable = true;
        bool hallowsEnd = true;
        std::string greeting;
        std::string innLabel;                   // empty means the stock text from menu 9733
        std::string vendorLabel;                // empty means the stock text from menu 9733
        std::string backLabel;
        uint32 textIdBase = 900100;
        std::shared_ptr<TofuInnkeeperMenu::Tree const> menu;    // never null
    };

    // The live state. Readers take a copy of the shared pointer under the lock and then use the immutable state without the lock, so a reload never changes a state that a gossip handler is reading.
    std::mutex sStateLock;
    std::shared_ptr<State const> sState;
    uint32 sGeneration = 0;

    std::shared_ptr<State const> GetState()
    {
        std::lock_guard<std::mutex> guard(sStateLock);
        return sState;
    }

    // tofu_innkeeper_api.h: the loaded menu, read only, for other modules.
    MenuSnapshot GetMenuSnapshot()
    {
        MenuSnapshot snapshot;
        if (std::shared_ptr<State const> state = GetState())
        {
            snapshot.generation = state->generation;
            snapshot.tree = state->menu;
        }
        return snapshot;
    }

    std::string MenuPath()
    {
        std::string file = sConfigMgr->GetOption<std::string>("TofuInnkeeper.MenuFile", "tofu_innkeeper_menu.yml");
        bool absolute = !file.empty() && (file[0] == '/' || file[0] == '\\' || (file.size() > 1 && file[1] == ':'));
        return absolute ? file : sConfigMgr->GetConfigPath() + "modules/" + file;
    }

    // Reads the menu file. Returns null when it cannot be used; the caller then keeps the previous menu.
    std::shared_ptr<TofuInnkeeperMenu::Tree const> LoadMenu(std::string const& path, bool havePrevious, std::size_t& warningCount)
    {
        char const* fallback = havePrevious ? "Keeping the previous menu." : "Kreemo shows only his stock buttons.";

        std::ifstream in(path, std::ios::binary);
        if (!in)
        {
            LOG_ERROR("module", "TofuInnkeeper: cannot open the menu file '{}' (conf TofuInnkeeper.MenuFile). {}", path, fallback);
            return nullptr;
        }

        auto tree = std::make_shared<TofuInnkeeperMenu::Tree>();
        std::vector<std::string> warnings;
        std::string error;
        bool ok = TofuInnkeeperMenu::Parse(in, *tree, warnings, error, [](float x, float y, float z, float o) { return Acore::IsValidMapCoord(x, y, z, o); });

        for (std::string const& warning : warnings)
            LOG_WARN("module", "TofuInnkeeper: {}: {}", path, warning);
        warningCount = warnings.size();

        if (!ok)
        {
            LOG_ERROR("module", "TofuInnkeeper: {}: {} {}", path, error, fallback);
            return nullptr;
        }

        return tree;
    }

    void Load(bool reload)
    {
        auto state = std::make_shared<State>();

        state->enable = sConfigMgr->GetOption<bool>("TofuInnkeeper.Enable", true);
        state->hallowsEnd = sConfigMgr->GetOption<bool>("TofuInnkeeper.HallowsEnd", true);
        state->greeting = sConfigMgr->GetOption<std::string>("TofuInnkeeper.Greeting", "Sigh... these stooopid keeds...");
        state->innLabel = sConfigMgr->GetOption<std::string>("TofuInnkeeper.InnLabel", "", false);
        state->vendorLabel = sConfigMgr->GetOption<std::string>("TofuInnkeeper.VendorLabel", "", false);
        state->backLabel = sConfigMgr->GetOption<std::string>("TofuInnkeeper.BackLabel", "Back");
        state->textIdBase = sConfigMgr->GetOption<uint32>("TofuInnkeeper.TextIdBase", 900100);

        if (state->backLabel.empty())
            state->backLabel = "Back";

        std::size_t oldKeys = sConfigMgr->GetKeysByString(OLD_KEY_PREFIX).size();
        if (oldKeys)
            LOG_WARN("module", "TofuInnkeeper: tofu_innkeeper.conf still has {} {}* key(s); they are ignored. Menus are now in the file of TofuInnkeeper.MenuFile; delete those lines.", oldKeys, OLD_KEY_PREFIX);

        std::shared_ptr<State const> previous = GetState();
        std::string const path = MenuPath();
        std::size_t warnings = 0;
        state->menu = LoadMenu(path, previous != nullptr, warnings);
        bool const fresh = state->menu != nullptr;
        if (!fresh)
            state->menu = previous ? previous->menu : std::make_shared<TofuInnkeeperMenu::Tree const>();

        {
            std::lock_guard<std::mutex> guard(sStateLock);
            state->generation = ++sGeneration;
            sState = state;
        }

        if (!fresh)
            return;

        TofuInnkeeperMenu::Tree const& menu = *state->menu;
        std::size_t pages = 0, teleports = 0, vendors = 0;
        for (Node const& node : menu.nodes)
        {
            if (node.kind == Kind::Teleport)
                ++teleports;
            else if (node.kind == Kind::Vendor)
                ++vendors;
            else
                ++pages;
        }

        LOG_INFO("module", "TofuInnkeeper: {} menu from {}: {} entries ({} pages, {} teleports, {} vendors, {} on the root page), text IDs {} to {}, {} warning(s).", reload ? "reloaded" : "loaded", path, menu.nodes.size(), pages, teleports, vendors, menu.rootChildren.size(), state->textIdBase, state->textIdBase + uint32(menu.nodes.size()), warnings);
    }

    bool IsHiddenFor(Player* player, Node const& node)
    {
#ifdef TOFU_HAS_POCKET_PORTAL
        if (node.kind == Kind::Teleport && PocketPortal::IsClosedTo(player, node.mapId, node.x, node.y, node.z))
            return true;
#endif
        return node.kind == Kind::Teleport && node.hideWithin > 0.0f && player->GetMapId() == node.mapId && player->IsWithinDist3d(node.x, node.y, node.z, node.hideWithin);
    }

    // A vendor button needs the vendor flag on the creature (the buy and sell handlers check it) and at least one loaded item in its npc_vendor list.
    bool HasVendorList(Creature* creature, uint32 vendorEntry)
    {
        if (!creature->IsVendor())
            return false;

        VendorItemData const* items = sObjectMgr->GetNpcVendorItemList(vendorEntry);
        return items && !items->Empty();
    }

    bool IsShownTo(Player* player, Creature* creature, Node const& node)
    {
        if (IsHiddenFor(player, node))
            return false;
        if (node.kind == Kind::Vendor && !HasVendorList(creature, node.vendorEntry))
            return false;
        return true;
    }

    // Overwrites the client's cached copy of textId with the given text (same packet layout as WorldSession::HandleNpcTextQueryOpcode).
    void SendNpcText(Player* player, uint32 textId, std::string const& text)
    {
        WorldPacket data(SMSG_NPC_TEXT_UPDATE, 100 + text.size() * 2);
        data << textId;
        for (uint8 i = 0; i < MAX_GOSSIP_TEXT_OPTIONS; ++i)
        {
            data << float(i == 0 ? 1.0f : 0.0f);   // probability: always the first variant
            data << text;                          // male text
            data << text;                          // female text
            data << uint32(0);                     // language: universal
            for (uint8 j = 0; j < MAX_GOSSIP_TEXT_EMOTES; ++j)
            {
                data << uint32(0);                 // emote delay
                data << uint32(0);                 // emote
            }
        }
        player->GetSession()->SendPacket(&data);
    }

    bool HasVendorItems(Creature* creature)
    {
        if (!creature->IsVendor())
            return false;

        VendorItemData const* items = creature->GetVendorItems();
        return items && !items->Empty();
    }

    // index -1 is the root page.
    void SendPage(Player* player, Creature* creature, State const& state, int32 index)
    {
        ClearGossipMenuFor(player);

        TofuInnkeeperMenu::Tree const& menu = *state.menu;
        uint32 const sender = state.generation;
        std::vector<uint32> const* children = &menu.rootChildren;
        std::string text = state.greeting;
        uint32 textId = state.textIdBase;

        if (index < 0)
        {
            if (state.hallowsEnd && IsEventActive(EVENT_HALLOWS_END) && !player->HasAura(SPELL_TRICKED_OR_TREATED))
                AddGossipItemFor(player, STOCK_EVENT_MENU, uint32(0), sender, ACTION_TRICK);

            if (creature->IsInnkeeper())
            {
                if (state.innLabel.empty())
                    AddGossipItemFor(player, STOCK_INN_MENU, STOCK_INN_OPTION_BIND, sender, ACTION_BIND);
                else
                    AddGossipItemFor(player, GOSSIP_ICON_INTERACT_2, state.innLabel, sender, ACTION_BIND);
            }

            if (HasVendorItems(creature))
            {
                if (state.vendorLabel.empty())
                    AddGossipItemFor(player, STOCK_INN_MENU, STOCK_INN_OPTION_VENDOR, sender, ACTION_VENDOR);
                else
                    AddGossipItemFor(player, GOSSIP_ICON_VENDOR, state.vendorLabel, sender, ACTION_VENDOR);
            }
        }
        else
        {
            Node const& node = menu.nodes[index];
            children = &node.children;
            text = node.text.empty() ? node.label : node.text;
            textId = state.textIdBase + 1 + uint32(index);
        }

        for (uint32 child : *children)
        {
            Node const& c = menu.nodes[child];
            if (!IsShownTo(player, creature, c))
                continue;
            AddGossipItemFor(player, c.icon, c.label, sender, ACTION_NODE_BASE + child);
        }

        if (index >= 0)
        {
            int32 parent = menu.nodes[index].parent;
            AddGossipItemFor(player, GOSSIP_ICON_CHAT, state.backLabel, sender, parent < 0 ? ACTION_ROOT : ACTION_NODE_BASE + uint32(parent));
        }

        SendNpcText(player, textId, text);
        SendGossipMenuFor(player, textId, creature->GetGUID());
    }
}

class npc_tofu_innkeeper : public CreatureScript
{
public:
    npc_tofu_innkeeper() : CreatureScript("npc_tofu_innkeeper") { }

    bool OnGossipHello(Player* player, Creature* creature) override
    {
        auto state = TofuInnkeeper::GetState();
        if (!state || !state->enable)
            return false;   // core default gossip

        player->TalkedToCreature(creature->GetEntry(), creature->GetGUID());
        TofuInnkeeper::SendPage(player, creature, *state, -1);
        return true;
    }

    bool OnGossipSelect(Player* player, Creature* creature, uint32 sender, uint32 action) override
    {
        using namespace TofuInnkeeper;

        ClearGossipMenuFor(player);

        auto state = GetState();
        if (!state || !state->enable)
        {
            CloseGossipMenuFor(player);
            return true;
        }

        // A menu opened before a .reload config carries the old generation; its node indexes may now point elsewhere, so start over at the root.
        if (sender != state->generation)
        {
            SendPage(player, creature, *state, -1);
            return true;
        }

        switch (action)
        {
            case ACTION_BIND:
                CloseGossipMenuFor(player);
                if (creature->IsInnkeeper())
                    player->SetBindPoint(creature->GetGUID());
                return true;
            case ACTION_VENDOR:
                CloseGossipMenuFor(player);
                if (HasVendorItems(creature))
                    player->GetSession()->SendListInventory(creature->GetGUID());
                return true;
            case ACTION_TRICK:
                CloseGossipMenuFor(player);
                if (state->hallowsEnd && IsEventActive(EVENT_HALLOWS_END) && !player->HasAura(SPELL_TRICKED_OR_TREATED))
                {
                    player->CastSpell(player, SPELL_TRICKED_OR_TREATED, true);
                    creature->CastSpell(player, roll_chance_i(50) ? SPELL_TRICK : SPELL_TREAT, true);
                }
                return true;
            case ACTION_ROOT:
                SendPage(player, creature, *state, -1);
                return true;
            default:
                break;
        }

        TofuInnkeeperMenu::Tree const& menu = *state->menu;
        if (action < ACTION_NODE_BASE || action - ACTION_NODE_BASE >= menu.nodes.size())
        {
            SendPage(player, creature, *state, -1);
            return true;
        }

        uint32 const index = action - ACTION_NODE_BASE;
        Node const& node = menu.nodes[index];
        switch (node.kind)
        {
            case Kind::Teleport:
                CloseGossipMenuFor(player);
                if (!IsHiddenFor(player, node) && !player->TeleportTo(node.mapId, node.x, node.y, node.z, node.o))
                    LOG_WARN("module", "TofuInnkeeper: teleport '{}' to map {} ({}, {}, {}) failed for {}.", node.path, node.mapId, node.x, node.y, node.z, player->GetName());
                return true;
            case Kind::Vendor:
                CloseGossipMenuFor(player);
                if (HasVendorList(creature, node.vendorEntry))
                    player->GetSession()->SendListInventory(creature->GetGUID(), node.vendorEntry);
                return true;
            case Kind::Page:
                break;
        }

        SendPage(player, creature, *state, int32(index));
        return true;
    }
};

class TofuInnkeeper_World : public WorldScript
{
public:
    TofuInnkeeper_World() : WorldScript("TofuInnkeeper_World", { WORLDHOOK_ON_AFTER_CONFIG_LOAD }) { }

    void OnAfterConfigLoad(bool reload) override
    {
        TofuInnkeeper::Load(reload);
    }
};

void AddSC_tofu_innkeeper()
{
    new TofuInnkeeper_World();
    new npc_tofu_innkeeper();
}
