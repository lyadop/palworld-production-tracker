#pragma once

#include "base_alias.hpp"
#include "dashboard_settings.hpp"
#include "metric_store.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

struct ImPlotContext;

namespace LoggingTracker
{
    class IconCache;

    class DashboardUI
    {
      public:
        DashboardUI(std::filesystem::path logs_dir, BaseAliasStore& aliases);
        ~DashboardUI();

        static void ApplyOverlayTheme(float ui_scale = 1.0f);

        // Call while the owning ImGui context & allocator are active before destroying ImGui context.
        void DestroyImPlotContext();

        void Render(const MetricStore& store,
                    bool bridge_active,
                    IconCache* icons = nullptr,
                    float ui_scale = 1.0f,
                    const char* source_label = nullptr);
        void RenderMiniHud(const MetricStore& store, bool bridge_active, IconCache* icons = nullptr, float ui_scale = 1.0f);
        // Returns true while the first-time setup window should stay open.
        bool RenderFirstTimeSetup(float ui_scale = 1.0f);

        HotkeyBinding GetToggleHotkey() const { return m_settings.toggle_hotkey; }
        std::string GetToggleHotkeyLabel() const { return FormatHotkey(m_settings.toggle_hotkey); }
        bool NeedsFirstTimeSetup() const { return !m_settings.first_time_setup_done; }
        void CompleteFirstTimeSetup();
        bool IsCapturingHotkey() const { return m_capturing_hotkey; }
        bool ConsumeHotkeyJustCaptured();

      private:
        void EnsureImPlotContext();
        void RefreshCacheIfNeeded(const MetricStore& store);
        void RenderKpiCards(IconCache* icons, float ui_scale);
        void RenderSettingsModal(const MetricStore& store, float ui_scale);
        bool RenderHotkeyCaptureControl(const char* id, float ui_scale, bool& esc_consumed);

        std::filesystem::path m_logs_dir;
        std::filesystem::path m_settings_path;
        BaseAliasStore& m_aliases;
        DashboardSettings m_settings{};
        ImPlotContext* m_implot_ctx{nullptr};

        FilterOptions m_filter{};
        FilterOptions m_cached_filter{};
        DashboardSnapshot m_cached_snap{};
        uint64_t m_cached_revision{0};
        uint64_t m_snapshot_rebuilds{0};
        bool m_has_cache{false};

        int m_window_idx{1}; // 0=1m, 1=5m, 2=15m, 3=1h
        int m_mode_idx{0};   // 0=Rate/min, 1=Total, 2=Stock
        bool m_auto_fit_y{true};

        char m_rename_buf[64]{};
        std::string m_selected_item_id;
        std::string m_export_status;

        bool m_capturing_hotkey{false};
        bool m_hotkey_just_captured{false};
        bool m_capture_wait_release{false};
    };
} // namespace LoggingTracker
