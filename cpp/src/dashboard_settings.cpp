#include "dashboard_settings.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace LoggingTracker
{
    namespace
    {
        struct NamedVk
        {
            int vk;
            const char* name;
        };

        constexpr NamedVk kNamedVks[] = {
            {0x08, "Backspace"},
            {0x09, "Tab"},
            {0x13, "Pause"},
            {0x14, "CapsLock"},
            {0x20, "Space"},
            {0x21, "PageUp"},
            {0x22, "PageDown"},
            {0x23, "End"},
            {0x24, "Home"},
            {0x25, "Left"},
            {0x26, "Up"},
            {0x27, "Right"},
            {0x28, "Down"},
            {0x2D, "Insert"},
            {0x2E, "Delete"},
            {0x6A, "NumMul"},
            {0x6B, "NumAdd"},
            {0x6D, "NumSub"},
            {0x6E, "NumDot"},
            {0x6F, "NumDiv"},
            {0x91, "ScrollLock"},
            {0xBA, "Semicolon"},
            {0xBB, "Equals"},
            {0xBC, "Comma"},
            {0xBD, "Minus"},
            {0xBE, "Period"},
            {0xBF, "Slash"},
            {0xC0, "Grave"},
            {0xDB, "LBracket"},
            {0xDC, "Backslash"},
            {0xDD, "RBracket"},
            {0xDE, "Quote"},
        };

        std::string Trim(std::string s)
        {
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
            {
                s.pop_back();
            }
            size_t start = 0;
            while (start < s.size() && (s[start] == ' ' || s[start] == '\t'))
            {
                ++start;
            }
            return s.substr(start);
        }

        std::string ToLowerAscii(std::string s)
        {
            for (char& ch : s)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return s;
        }

        bool ParseIntStrict(const std::string& s, int& out)
        {
            if (s.empty())
            {
                return false;
            }
            char* end = nullptr;
            const long v = std::strtol(s.c_str(), &end, 10);
            if (end == s.c_str() || *end != '\0')
            {
                return false;
            }
            out = static_cast<int>(v);
            return true;
        }

        std::string FormatVkName(int vk)
        {
            if (vk >= 0x70 && vk <= 0x87)
            {
                return "F" + std::to_string(vk - 0x70 + 1);
            }
            if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'))
            {
                return std::string(1, static_cast<char>(vk));
            }
            if (vk >= 0x60 && vk <= 0x69)
            {
                return "Num" + std::to_string(vk - 0x60);
            }
            for (const auto& entry : kNamedVks)
            {
                if (entry.vk == vk)
                {
                    return entry.name;
                }
            }
            char buf[16]{};
            std::snprintf(buf, sizeof(buf), "0x%02X", vk & 0xFF);
            return buf;
        }

        bool ParseVkName(const std::string& token, int& out_vk)
        {
            const std::string low = ToLowerAscii(Trim(token));
            if (low.empty())
            {
                return false;
            }
            if (low.size() == 1)
            {
                const unsigned char c = static_cast<unsigned char>(low[0]);
                if (c >= 'a' && c <= 'z')
                {
                    out_vk = static_cast<int>('A' + (c - 'a'));
                    return true;
                }
                if (c >= '0' && c <= '9')
                {
                    out_vk = static_cast<int>(c);
                    return true;
                }
            }
            if (low[0] == 'f' && low.size() >= 2)
            {
                int num = 0;
                if (ParseIntStrict(low.substr(1), num) && num >= 1 && num <= 24)
                {
                    out_vk = 0x70 + (num - 1);
                    return true;
                }
            }
            if (low.rfind("num", 0) == 0 && low.size() == 4 && low[3] >= '0' && low[3] <= '9')
            {
                out_vk = 0x60 + (low[3] - '0');
                return true;
            }
            if (low == "tilde")
            {
                out_vk = 0xC0;
                return true;
            }
            if (low == "pgup")
            {
                out_vk = 0x21;
                return true;
            }
            if (low == "pgdn" || low == "pgdown")
            {
                out_vk = 0x22;
                return true;
            }
            if (low == "ins")
            {
                out_vk = 0x2D;
                return true;
            }
            if (low == "del")
            {
                out_vk = 0x2E;
                return true;
            }
            for (const auto& entry : kNamedVks)
            {
                if (low == ToLowerAscii(entry.name))
                {
                    out_vk = entry.vk;
                    return true;
                }
            }
            if (low.rfind("0x", 0) == 0 && low.size() > 2)
            {
                char* end = nullptr;
                const long v = std::strtol(low.c_str() + 2, &end, 16);
                if (end != low.c_str() + 2 && *end == '\0' && IsValidHotkeyVk(static_cast<int>(v)))
                {
                    out_vk = static_cast<int>(v);
                    return true;
                }
            }
            return false;
        }
    } // namespace

    bool IsValidHotkeyVk(int vk)
    {
        if (vk >= 0x70 && vk <= 0x87) return true; // F1..F24
        if (vk >= 'A' && vk <= 'Z') return true;
        if (vk >= '0' && vk <= '9') return true;
        if (vk >= 0x60 && vk <= 0x69) return true; // Num0..Num9
        for (const auto& entry : kNamedVks)
        {
            if (entry.vk == vk)
            {
                return true;
            }
        }
        return false;
    }

    std::string FormatHotkey(const HotkeyBinding& binding)
    {
        std::string out;
        if ((binding.mods & HotkeyBinding::kModCtrl) != 0)
        {
            out += "Ctrl+";
        }
        if ((binding.mods & HotkeyBinding::kModAlt) != 0)
        {
            out += "Alt+";
        }
        if ((binding.mods & HotkeyBinding::kModShift) != 0)
        {
            out += "Shift+";
        }
        out += FormatVkName(binding.vk);
        return out;
    }

    bool ParseHotkey(const std::string& text, HotkeyBinding& out)
    {
        const std::string trimmed = Trim(text);
        if (trimmed.empty())
        {
            return false;
        }

        int mods = 0;
        int vk = 0;
        bool has_key = false;

        size_t pos = 0;
        while (pos <= trimmed.size())
        {
            size_t next = trimmed.find('+', pos);
            const std::string part = Trim(next == std::string::npos ? trimmed.substr(pos) : trimmed.substr(pos, next - pos));
            if (part.empty())
            {
                return false;
            }
            const std::string low = ToLowerAscii(part);
            if (low == "ctrl" || low == "control")
            {
                mods |= HotkeyBinding::kModCtrl;
            }
            else if (low == "alt")
            {
                mods |= HotkeyBinding::kModAlt;
            }
            else if (low == "shift")
            {
                mods |= HotkeyBinding::kModShift;
            }
            else
            {
                if (has_key || !ParseVkName(part, vk) || !IsValidHotkeyVk(vk))
                {
                    return false;
                }
                has_key = true;
            }

            if (next == std::string::npos)
            {
                break;
            }
            pos = next + 1;
        }

        if (!has_key)
        {
            return false;
        }
        out.vk = vk;
        out.mods = mods & HotkeyBinding::kModMask;
        return true;
    }

    void DashboardSettings::ResetDefaults()
    {
        dash_sort_idx = kDefaultDashSortIdx;
        hud_sort_idx = kDefaultHudSortIdx;
        idle_demote_idx = kDefaultIdleDemoteIdx;
        hud_max_items = kDefaultHudMaxItems;
        item_lang_idx = kDefaultItemLangIdx;
        toggle_hotkey = HotkeyBinding{};
        show_power = false;
    }

    void DashboardSettings::Clamp()
    {
        dash_sort_idx = std::clamp(dash_sort_idx, 0, 2);
        hud_sort_idx = std::clamp(hud_sort_idx, 0, 2);
        idle_demote_idx = std::clamp(idle_demote_idx, 0, 2);
        hud_max_items = std::clamp(hud_max_items, 0, kMaxHudItemsLimit);
        item_lang_idx = std::clamp(item_lang_idx, kLangEnglish, kLangKorean);
        toggle_hotkey.mods &= HotkeyBinding::kModMask;
        if (!IsValidHotkeyVk(toggle_hotkey.vk))
        {
            toggle_hotkey = HotkeyBinding{};
        }
    }

    bool DashboardSettings::Load(const std::filesystem::path& ini_path)
    {
        ResetDefaults();
        first_time_setup_done = false;

        std::error_code ec;
        if (!std::filesystem::exists(ini_path, ec))
        {
            return false;
        }
        std::ifstream in(ini_path);
        if (!in.is_open())
        {
            return false;
        }

        std::string line;
        while (std::getline(in, line))
        {
            line = Trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';')
            {
                continue;
            }
            const size_t eq = line.find('=');
            if (eq == std::string::npos || eq == 0)
            {
                continue;
            }
            const std::string key = Trim(line.substr(0, eq));
            const std::string val = Trim(line.substr(eq + 1));

            if (key == "item_lang")
            {
                const std::string low = ToLowerAscii(val);
                if (low == "en" || low == "english" || low == "0")
                {
                    item_lang_idx = kLangEnglish;
                }
                else if (low == "ko" || low == "kr" || low == "korean" || low == "1")
                {
                    item_lang_idx = kLangKorean;
                }
                continue;
            }
            if (key == "toggle_hotkey")
            {
                HotkeyBinding parsed_hk{};
                if (ParseHotkey(val, parsed_hk))
                {
                    toggle_hotkey = parsed_hk;
                }
                continue;
            }
            if (key == "first_time_setup_done")
            {
                const std::string low = ToLowerAscii(val);
                if (low == "1" || low == "true")
                {
                    first_time_setup_done = true;
                }
                else if (low == "0" || low == "false")
                {
                    first_time_setup_done = false;
                }
                continue;
            }
            if (key == "show_power")
            {
                const std::string low = ToLowerAscii(val);
                if (low == "1" || low == "true")
                {
                    show_power = true;
                }
                else if (low == "0" || low == "false")
                {
                    show_power = false;
                }
                continue;
            }

            int parsed = 0;
            if (!ParseIntStrict(val, parsed))
            {
                continue;
            }

            if (key == "dash_sort_idx")
            {
                dash_sort_idx = parsed;
            }
            else if (key == "hud_sort_idx")
            {
                hud_sort_idx = parsed;
            }
            else if (key == "idle_demote_idx")
            {
                idle_demote_idx = parsed;
            }
            else if (key == "hud_max_items")
            {
                hud_max_items = parsed;
            }
        }

        Clamp();
        return true;
    }

    bool DashboardSettings::Save(const std::filesystem::path& ini_path) const
    {
        std::error_code ec;
        if (ini_path.has_parent_path())
        {
            std::filesystem::create_directories(ini_path.parent_path(), ec);
        }
        std::ofstream out(ini_path, std::ios::trunc);
        if (!out.is_open())
        {
            return false;
        }

        DashboardSettings clamped = *this;
        clamped.Clamp();

        out << "# LoggingTracker dashboard & HUD settings\n";
        out << "# item_lang: en (English) or ko (Korean)\n";
        out << "# toggle_hotkey examples: F8, F9, Insert, Home, O, Alt+P, Ctrl+Shift+P\n";
        out << "# Fallback shortcut (always active): Alt+Shift+I\n";
        out << "dash_sort_idx=" << clamped.dash_sort_idx << "\n";
        out << "hud_sort_idx=" << clamped.hud_sort_idx << "\n";
        out << "idle_demote_idx=" << clamped.idle_demote_idx << "\n";
        out << "hud_max_items=" << clamped.hud_max_items << "\n";
        out << "item_lang=" << (clamped.item_lang_idx == kLangKorean ? "ko" : "en") << "\n";
        out << "toggle_hotkey=" << FormatHotkey(clamped.toggle_hotkey) << "\n";
        out << "show_power=" << (clamped.show_power ? 1 : 0) << "\n";
        out << "first_time_setup_done=" << (clamped.first_time_setup_done ? 1 : 0) << "\n";
        return true;
    }

    std::string GetItemDisplayName(const std::string& item_id, int item_lang_idx)
    {
        struct ItemNameEntry
        {
            const char* id;
            const char* en;
            const char* ko;
        };

        static constexpr ItemNameEntry kItemNames[] = {
            {"Wood", "Wood", "목재"},
            {"Wood_Fine", "Hardwood", "단단한 목재"},
            {"Stone", "Stone", "돌"},
            {"CopperOre", "Ore", "금속 광석"},
            {"Coal", "Coal", "석탄"},
            {"Sulfur", "Sulfur", "유황"},
            {"Quartz", "Pure Quartz", "순수한 석영"},
            {"RainbowCrystal", "Hexolite Quartz", "헥소 석영"},
            {"SkyIslandOre", "Soralite", "솔라이트"},
            {"ManganeseOre", "Coralum Ore", "코랄리움 광석"},
            {"Chromium", "Chromite", "크로마이트"},
            {"CrudeOil", "Crude Oil", "원유"},
            {"CopperIngot", "Ingot", "금속 주괴"},
            {"IronIngot", "Refined Ingot", "제련 주괴"},
            {"StealIngot", "Pal Metal Ingot", "팰 금속 주괴"},
            {"Plastic", "Plasteel", "플라스틸"},
            {"SkyislandIngot", "Soralite Ingot", "솔라이트 주괴"},
            {"StainlessSteel", "Hexolite", "헥소라이트"},
            {"ManganeseIngot", "Coralum Ingot", "코랄리움 주괴"},
            {"Charcoal", "Charcoal", "숯"},
            {"Pal_crystal_S", "Paldium Fragment", "팰지움 파편"},
            {"Flour", "Flour", "밀가루"},
            {"Fiber", "Fiber", "섬유"},
            {"PalUpgradeStone", "Small Pal Soul", "작은 팰 영혼"},
            {"PalUpgradeStone2", "Medium Pal Soul", "중간 팰 영혼"},
            {"PalUpgradeStone3", "Large Pal Soul", "대형 팰 영혼"},
            {"PalUpgradeStone4", "Giant Pal Soul", "극한 팰 영혼"},
            {"PowerGen", "Power Gen", "전력 생산"},
            {"PowerUse", "Power Use", "전력 소비"},
        };

        const bool use_ko = (item_lang_idx == DashboardSettings::kLangKorean);
        for (const auto& entry : kItemNames)
        {
            if (item_id == entry.id)
            {
                return use_ko ? entry.ko : entry.en;
            }
        }
        return item_id;
    }
} // namespace LoggingTracker
