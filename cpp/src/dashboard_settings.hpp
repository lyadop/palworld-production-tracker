#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace LoggingTracker
{
    struct HotkeyBinding
    {
        static constexpr int kModCtrl = 1 << 0;
        static constexpr int kModAlt = 1 << 1;
        static constexpr int kModShift = 1 << 2;
        static constexpr int kModMask = kModCtrl | kModAlt | kModShift;

        static constexpr int kDefaultVk = 0x77;     // VK_F8
        static constexpr int kDefaultMods = 0;

        // Always-available fallback combo: Alt + Shift + I
        static constexpr int kFallbackVk = 0x49;    // 'I'
        static constexpr int kFallbackMods = kModAlt | kModShift;

        int vk{kDefaultVk};
        int mods{kDefaultMods};

        bool operator==(const HotkeyBinding&) const = default;
    };

    bool IsValidHotkeyVk(int vk);
    std::string FormatHotkey(const HotkeyBinding& binding);
    bool ParseHotkey(const std::string& text, HotkeyBinding& out);

    struct DashboardSettings
    {
        static constexpr int kDefaultDashSortIdx = 1;   // 1m Rate
        static constexpr int kDefaultHudSortIdx = 1;    // 1m Rate
        static constexpr int kDefaultIdleDemoteIdx = 1; // 3 min
        static constexpr int kDefaultHudMaxItems = 10;  // 0 = All, 1..30
        static constexpr int kMaxHudItemsLimit = 30;
        static constexpr int kLangEnglish = 0;
        static constexpr int kLangKorean = 1;
        static constexpr int kDefaultItemLangIdx = kLangEnglish;

        int dash_sort_idx{kDefaultDashSortIdx};
        int hud_sort_idx{kDefaultHudSortIdx};
        int idle_demote_idx{kDefaultIdleDemoteIdx};
        int hud_max_items{kDefaultHudMaxItems};
        int item_lang_idx{kDefaultItemLangIdx};
        HotkeyBinding toggle_hotkey{};
        bool show_power{false};
        bool first_time_setup_done{false};

        void ResetDefaults();
        void Clamp();
        bool Load(const std::filesystem::path& ini_path);
        bool Save(const std::filesystem::path& ini_path) const;

        bool operator==(const DashboardSettings&) const = default;
    };

    std::string GetItemDisplayName(const std::string& item_id, int item_lang_idx);
} // namespace LoggingTracker
