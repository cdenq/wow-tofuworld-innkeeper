/* Tofu Worldview: parser for tofu_innkeeper_menu.yml (format in conf/tofu_innkeeper_menu.yml.dist). Uses fkYAML, the header-only YAML library the core ships in deps/fkYAML (include path added by mod-tofu-innkeeper.cmake). */

#include "tofu_innkeeper_menu.h"

#include <fkYAML/node.hpp>

#include <cmath>
#include <exception>
#include <iterator>

namespace TofuInnkeeperMenu
{
    namespace
    {
        // Mappings keep the order they are written in (std::map, fkYAML's default, would sort them by name).
        using YamlNode = fkyaml::basic_node<std::vector, fkyaml::ordered_map>;

        class Parser
        {
        public:
            Parser(Tree& tree, std::vector<std::string>& warnings, CoordCheck const& coordCheck) : _tree(tree), _warnings(warnings), _coordCheck(coordCheck) { }

            // A page's entries: a list of one-key mappings (order guaranteed by YAML) or a mapping (order as written).
            void ParseEntries(YamlNode const& value, std::int32_t parent, std::string const& where)
            {
                if (value.is_sequence())
                {
                    for (YamlNode const& item : value.as_seq())
                    {
                        if (!item.is_mapping() || item.size() != 1)
                        {
                            Warn(where + ": a list item is not a single '\"Label\": value' entry. Skipped.");
                            continue;
                        }

                        for (auto const& [key, child] : item.as_map())
                            ParseEntry(key, child, parent, where);
                    }
                }
                else if (value.is_mapping())
                {
                    for (auto const& [key, child] : value.as_map())
                        ParseEntry(key, child, parent, where);
                }
            }

        private:
            void Warn(std::string const& text)
            {
                _warnings.push_back(text);
            }

            static bool ToFloat(YamlNode const& n, double& out)
            {
                if (n.is_integer())
                {
                    out = double(n.get_value<std::int64_t>());
                    return true;
                }

                if (n.is_float_number())
                {
                    out = n.get_value<double>();
                    return std::isfinite(out);
                }

                return false;
            }

            static bool ToUInt(YamlNode const& n, std::uint32_t max, std::uint32_t& out)
            {
                if (!n.is_integer())
                    return false;

                std::int64_t v = n.get_value<std::int64_t>();
                if (v < 0 || v > std::int64_t(max))
                    return false;

                out = std::uint32_t(v);
                return true;
            }

            static bool ToIcon(YamlNode const& n, std::uint32_t& out)
            {
                std::uint32_t icon;
                if (!ToUInt(n, MAX_ICON, icon) || icon == 14 || icon == 15)
                    return false;

                out = icon;
                return true;
            }

            // [map, x, y, z, orientation] or [map, x, y, z, orientation, icon]. Returns false and warns when the value is unusable.
            bool ParseTeleport(YamlNode const& value, Node& node)
            {
                YamlNode::sequence_type const& seq = value.as_seq();
                double c[5];
                bool ok = (seq.size() == 5 || seq.size() == 6) && ToUInt(seq[0], 0xFFFFFFFFu, node.mapId);
                for (std::size_t i = 1; ok && i < 5; ++i)
                    ok = ToFloat(seq[i], c[i]);

                if (!ok)
                {
                    Warn("'" + node.path + "': teleport value must be [map, x, y, z, orientation] or [map, x, y, z, orientation, icon], all numbers. Skipped.");
                    return false;
                }

                node.x = float(c[1]);
                node.y = float(c[2]);
                node.z = float(c[3]);
                node.o = float(c[4]);

                if (_coordCheck && !_coordCheck(node.x, node.y, node.z, node.o))
                {
                    Warn("'" + node.path + "': coordinates are outside the map grid. Skipped.");
                    return false;
                }

                node.kind = Kind::Teleport;
                node.icon = ICON_TELEPORT;
                if (seq.size() == 6 && !ToIcon(seq[5], node.icon))
                {
                    Warn("'" + node.path + "': icon must be a whole number from 0 to 20, not 14 or 15. Using " + std::to_string(ICON_TELEPORT) + ".");
                    node.icon = ICON_TELEPORT;
                }

                return true;
            }

            static bool IsTeleportList(YamlNode const& value)
            {
                return value.is_sequence() && value.size() > 0 && value.as_seq().front().is_scalar();
            }

            // The long form: a mapping with the keys text, menu, icon, teleport, hide_within, and vendor. Sets *menu to the menu value when the entry is a page with buttons. Returns false when the entry is skipped.
            bool ParseLongForm(YamlNode const& value, Node& node, YamlNode const** menu)
            {
                YamlNode const* text = nullptr;
                YamlNode const* icon = nullptr;
                YamlNode const* teleport = nullptr;
                YamlNode const* hideWithin = nullptr;
                YamlNode const* vendor = nullptr;
                *menu = nullptr;

                for (auto const& [key, field] : value.as_map())
                {
                    std::string name = key.is_string() ? key.get_value<std::string>() : std::string();
                    if (name == "text")
                        text = &field;
                    else if (name == "menu")
                        *menu = &field;
                    else if (name == "icon")
                        icon = &field;
                    else if (name == "teleport")
                        teleport = &field;
                    else if (name == "hide_within")
                        hideWithin = &field;
                    else if (name == "vendor")
                        vendor = &field;
                    else
                        Warn("'" + node.path + "': unknown key '" + name + "' (expected text, menu, icon, teleport, hide_within, or vendor; a submenu's buttons go under menu:). Ignored.");
                }

                if (teleport && vendor)
                {
                    Warn("'" + node.path + "': has both teleport and vendor (a button can do only one). Skipped.");
                    return false;
                }

                if (teleport)
                {
                    if (!IsTeleportList(*teleport))
                    {
                        Warn("'" + node.path + "': teleport must be [map, x, y, z, orientation]. Skipped.");
                        return false;
                    }

                    if (!ParseTeleport(*teleport, node))
                        return false;

                    if (hideWithin)
                    {
                        double yards;
                        if (!ToFloat(*hideWithin, yards) || yards < 0.0)
                            Warn("'" + node.path + "': hide_within must be a number of yards, 0 or more. Using 0.");
                        else
                            node.hideWithin = float(yards);
                    }
                }
                else if (vendor)
                {
                    if (!ToUInt(*vendor, 0xFFFFFFFFu, node.vendorEntry) || node.vendorEntry == 0)
                    {
                        Warn("'" + node.path + "': vendor must be an npc_vendor entry (a whole number above 0). Skipped.");
                        return false;
                    }

                    node.kind = Kind::Vendor;
                    node.icon = ICON_VENDOR;
                }

                if (hideWithin && node.kind != Kind::Teleport)
                    Warn("'" + node.path + "': hide_within works only on a teleport. Ignored.");

                if (icon && !ToIcon(*icon, node.icon))
                    Warn("'" + node.path + "': icon must be a whole number from 0 to 20, not 14 or 15. Using " + std::to_string(node.icon) + ".");

                if (text)
                {
                    if (node.kind != Kind::Page)
                        Warn("'" + node.path + "': text is shown only on a page; a teleport or vendor button opens none. Ignored.");
                    else if (text->is_null())
                    {
                        // text: with no value, same as no text
                    }
                    else if (!text->is_string())
                        Warn("'" + node.path + "': text must be text (put it in double quotes). Ignored.");
                    else
                        node.text = text->get_value<std::string>();
                }

                if (*menu)
                {
                    if (node.kind != Kind::Page)
                    {
                        Warn("'" + node.path + "': menu is ignored on a teleport or vendor button, which opens no page. Its buttons are skipped.");
                        *menu = nullptr;
                    }
                    else if ((*menu)->is_null())
                        *menu = nullptr;
                    else if (!(*menu)->is_sequence() && !(*menu)->is_mapping())
                    {
                        Warn("'" + node.path + "': menu must be a list of '\"Label\": value' entries. Its buttons are skipped.");
                        *menu = nullptr;
                    }
                }

                return true;
            }

            void ParseEntry(YamlNode const& key, YamlNode const& value, std::int32_t parent, std::string const& where)
            {
                if (!key.is_string() || key.get_value<std::string>().empty())
                {
                    Warn(where + ": an entry has an empty or non-text label (put the label in double quotes). Skipped.");
                    return;
                }

                std::string const label = key.get_value<std::string>();
                std::string const path = parent < 0 ? label : _tree.nodes[parent].path + " > " + label;

                if (_tree.nodes.size() >= MAX_NODES)
                {
                    if (!_full)
                        Warn("More than " + std::to_string(MAX_NODES) + " entries; '" + path + "' and every later entry are skipped.");
                    _full = true;
                    return;
                }

                Node node;
                node.label = label;
                node.path = path;
                node.parent = parent;

                YamlNode const* menu = nullptr;

                if (value.is_null())
                {
                    // A page with no text and no buttons (only Back).
                }
                else if (IsTeleportList(value))
                {
                    if (!ParseTeleport(value, node))
                        return;
                }
                else if (value.is_sequence())
                    menu = &value;
                else if (value.is_mapping())
                {
                    if (!ParseLongForm(value, node, &menu))
                        return;
                }
                else
                {
                    Warn("'" + path + "': value is not a teleport list [map, x, y, z, orientation], a list of buttons, or a mapping with text, menu, icon, teleport, hide_within, or vendor. Skipped.");
                    return;
                }

                std::uint32_t const index = std::uint32_t(_tree.nodes.size());
                std::vector<std::uint32_t>& siblings = parent < 0 ? _tree.rootChildren : _tree.nodes[parent].children;
                std::size_t const limit = parent < 0 ? MAX_ROOT_BUTTONS : MAX_PAGE_BUTTONS;
                if (siblings.size() >= limit)
                {
                    Warn("'" + path + "': its page already has " + std::to_string(limit) + " buttons, the most it can show. Skipped.");
                    return;
                }

                // siblings can be a member of a node in _tree.nodes, so use it before nodes.push_back, which can move every node.
                siblings.push_back(index);
                _tree.nodes.push_back(node);

                if (menu)
                    ParseEntries(*menu, std::int32_t(index), "'" + path + "'");
            }

            Tree& _tree;
            std::vector<std::string>& _warnings;
            CoordCheck const& _coordCheck;
            bool _full = false;
        };

        // The line without a trailing comment and trailing spaces. Sets inQuote when a double-quoted text stays open at the end of the line.
        std::string StripLine(std::string const& line, bool& inQuote)
        {
            std::size_t end = line.size();
            for (std::size_t i = 0; i < line.size(); ++i)
            {
                char c = line[i];
                if (inQuote)
                {
                    if (c == '\\')
                        ++i;
                    else if (c == '"')
                        inQuote = false;
                }
                else if (c == '"')
                    inQuote = true;
                else if (c == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t'))
                {
                    end = i;
                    break;
                }
            }

            while (end > 0 && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
                --end;
            return line.substr(0, end);
        }

        std::size_t Indent(std::string const& line)
        {
            std::size_t n = 0;
            while (n < line.size() && line[n] == ' ')
                ++n;
            return n;
        }

        // fkYAML 0.4.2 misreads a block entry with an empty value ('- "Label":' with nothing after the colon and nothing indented under it): it throws an indentation error, or it nests the next entries under that one. Writes ' ~' (an explicit empty value) after every such colon, so an empty value always means an empty page.
        std::string FillEmptyValues(std::string const& text)
        {
            std::vector<std::string> lines;
            std::size_t start = 0;
            while (start <= text.size())
            {
                std::size_t nl = text.find('\n', start);
                if (nl == std::string::npos)
                {
                    lines.push_back(text.substr(start));
                    break;
                }
                lines.push_back(text.substr(start, nl - start));
                start = nl + 1;
            }

            std::vector<std::string> stripped(lines.size());
            std::vector<bool> startsInQuote(lines.size());
            bool inQuote = false;
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                startsInQuote[i] = inQuote;
                stripped[i] = StripLine(lines[i], inQuote);
            }

            std::string out;
            out.reserve(text.size() + 64);
            for (std::size_t i = 0; i < lines.size(); ++i)
            {
                std::string const& s = stripped[i];
                bool empty = false;
                if (!startsInQuote[i] && !s.empty() && s.back() == ':' && s.find_first_not_of(' ') != std::string::npos)
                {
                    // The key starts after the indent and after any "- " list markers.
                    std::size_t keyIndent = Indent(s);
                    while (s.compare(keyIndent, 2, "- ") == 0)
                    {
                        keyIndent += 2;
                        while (keyIndent < s.size() && s[keyIndent] == ' ')
                            ++keyIndent;
                    }

                    // The next line with content decides: deeper means children; the same column is children only for a compact list ("- " under "menu:").
                    empty = true;
                    for (std::size_t j = i + 1; j < lines.size(); ++j)
                    {
                        std::string const& next = stripped[j];
                        if (next.find_first_not_of(" \t") == std::string::npos)
                            continue;
                        std::size_t nextIndent = Indent(next);
                        bool isListItem = next.compare(nextIndent, 2, "- ") == 0 || next.compare(nextIndent, std::string::npos, "-") == 0;
                        empty = nextIndent < keyIndent || (nextIndent == keyIndent && !isListItem);
                        break;
                    }
                }

                out += empty ? s + " ~" : lines[i];
                if (i + 1 < lines.size())
                    out += '\n';
            }

            return out;
        }
    }

    bool Parse(std::istream& in, Tree& tree, std::vector<std::string>& warnings, std::string& error, CoordCheck const& coordCheck)
    {
        tree.nodes.clear();
        tree.rootChildren.clear();

        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

        YamlNode root;
        try
        {
            root = YamlNode::deserialize(FillEmptyValues(text));
        }
        catch (std::exception const& e)
        {
            error = std::string("YAML error: ") + e.what();
            return false;
        }

        if (!root.is_sequence() && !root.is_mapping())
        {
            error = "the file's top level must be a list of '\"Label\": value' entries.";
            return false;
        }

        try
        {
            Parser(tree, warnings, coordCheck).ParseEntries(root, -1, "top level");
        }
        catch (std::exception const& e)
        {
            error = std::string("YAML error: ") + e.what();
            return false;
        }

        return true;
    }
}
