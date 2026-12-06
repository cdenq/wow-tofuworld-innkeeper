# wow-tofuworld-innkeeper

AzerothCore module for the Tofu Worldview server (mod-playerbots fork of azerothcore-wotlk, WotLK 3.3.5a). It adds Kreemo <Innkeeper>, an innkeeper whose menus are built from a YAML file (`tofu_innkeeper_menu.yml`) and can be changed live with `.reload config`.

## What it does

- SQL (`data/sql/db-world/updates/tofu_innkeeper_2026_11_20_00_kreemo.sql`, applied by the worldserver's updater as a module file): creature_template 900003 Kreemo, subname Innkeeper, level 80, faction 35, npcflag 69761 (gossip, vendor, repair, innkeeper), ScriptName `npc_tofu_innkeeper`, and creature_template_model 900003 with display 7346 (the Gadgetzan innkeeper's goblin model). No spawn; the server spawns him with a Tofu custom SQL file.
- C++ (`src/tofu_innkeeper.cpp`, the script; `src/tofu_innkeeper_menu.cpp`, the menu file parser, which uses the core's header-only fkYAML in `deps/fkYAML`, added to the include path by `mod-tofu-innkeeper.cmake`):
  - First page: the greeting, the stock innkeeper buttons (Make this inn your home., Let me browse your goods. while Kreemo has `npc_vendor` items, Trick or Treat! during Hallow's End), then the menu file's entries in file order.
  - Every entry opens a page with its text, its buttons, and Back, unless it is a teleport button (`teleport:` or a `[map, x, y, z, orientation]` value) or a vendor button (`vendor:`).
  - A vendor button opens another `npc_vendor` list (a multivendor list; the entry needs no creature_template row) in Kreemo's vendor window, which keeps his Repair and sell functions. The shipped menu file has the ammunition button, list 900043 (custom SQL `tofu_2026_11_22_06_kreemo_ammo_vendor` in wow-tofuworld-internal). The button is hidden while that list has no items.
  - The conf and the menu file are read at startup and on `.reload config`; a missing or broken menu file at a reload keeps the previous menu. Each page's text is sent to the client right before the page (`SMSG_NPC_TEXT_UPDATE`), overwriting the client's cached copy, so players never delete their Cache folder after a text change.
  - A page opened before a reload falls back to the first page when clicked, since its buttons may point at menus that moved.

## Install

1. Copy this repo folder, with `.git`, into the deploy set `WoW Projects\modules` under the folder name `mod-tofu-innkeeper` (the core calls the loader `Addmod_tofu_innkeeperScripts` from that folder name), and run `Update Source.bat` (answer Y to Rebuild anyway).
2. In `C:\Build\bin\RelWithDebInfo\configs\modules`, copy `tofu_innkeeper.conf.dist` to `tofu_innkeeper.conf`, and copy `conf/tofu_innkeeper_menu.yml.dist` from this repo to `tofu_innkeeper_menu.yml` (the build copies only `.conf.dist` files).
3. Start the servers. Test with `.npc add temp 900003` as a GM (a temporary spawn that is not saved to the database; plain `.npc add` would write a permanent `creature` row outside the custom SQL files).

## Configuration

| Key | Default | Meaning |
|---|---|---|
| `TofuInnkeeper.Enable` | 1 | Custom menus on |
| `TofuInnkeeper.HallowsEnd` | 1 | Trick or Treat! button during Hallow's End |
| `TofuInnkeeper.Greeting` | Kreemo's greeting | First page text |
| `TofuInnkeeper.InnLabel` | empty (stock text) | Hearthstone button label |
| `TofuInnkeeper.VendorLabel` | empty (stock text) | Vendor button label |
| `TofuInnkeeper.BackLabel` | Back | Back button label |
| `TofuInnkeeper.TextIdBase` | 900100 | First of 100 text IDs used by the pages; no `npc_text` row may use the range |
| `TofuInnkeeper.MenuFile` | tofu_innkeeper_menu.yml | The menu file; a plain name is looked up in `configs/modules`, a full path is used as is |

Conf values cannot contain double quotes (the core's conf parser removes them). Keys `TofuInnkeeper.Menu.<id>.<Field>`, the menu format before 2026-12-06, are ignored with a warning.

## Menu file

The format is described at the top of `conf/tofu_innkeeper_menu.yml.dist`. It is the A.R.T.H.A.S menu format of mod-pocket-portal plus a long form:

- `"Label": [map, x, y, z, orientation]` (optional 6th number: icon) is a teleport; `"Label":` with buttons indented under it is a page; `"Label":` with nothing under it (or `{}`) is a page with only Back.
- Long form: `"Label": { text: ..., menu: [...], icon: ..., teleport: [...], hide_within: ..., vendor: ... }`, or the same keys on indented lines.
- Limits: 99 entries; 29 buttons on the first page, 31 on the others. `$n` is the player's name, `$c` the class, `$r` the race, `$B` a line break.

## Updating the menus

1. Edit `configs\modules\tofu_innkeeper_menu.yml` (keep a dated `.bak-<yyyymmdd>` copy next to it).
2. In game as a GM, or at the worldserver console: `.reload config` (console: `reload config`).
3. Check Server.log for `TofuInnkeeper: reloaded menu from ...` with `0 warning(s)`, and for any `TofuInnkeeper:` warning.

## Check

- Server.log at startup, with the shipped menu file: `TofuInnkeeper: loaded menu from configs/modules/tofu_innkeeper_menu.yml: 25 entries (23 pages, 1 teleports, 1 vendors, 3 on the root page), text IDs 900100 to 900125, 0 warning(s).`
- SQL (acore_world): `SELECT entry, name, subname, npcflag, ScriptName FROM creature_template WHERE entry = 900003;` = 900003, Kreemo, Innkeeper, 69761, npc_tofu_innkeeper.
- In game: Kreemo shows the greeting with Make this inn your home., Let me browse your goods., Let me see your in-stock ammunition., Guild Hub (away from the hub), and What's new in Azeroth?; the ammunition button opens the 14 arrows and bullets with the Repair buttons; What's new opens Systems, Content, Features, and Back, each listing its entries; Make this inn your home. asks to bind the hearthstone there.
