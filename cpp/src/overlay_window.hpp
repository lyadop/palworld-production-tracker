#pragma once

#include "dashboard_ui.hpp"
#include "metric_store.hpp"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace LoggingTracker
{
    enum class OverlayMode
    {
        Hidden = 0,
        MiniHud = 1,
        FullDashboard = 2,
        FirstTimeSetup = 3,
    };

    class OverlayWindow
    {
      public:
        OverlayWindow(const MetricStore& store,
                      const std::atomic<bool>& bridge_active,
                      BaseAliasStore& aliases,
                      std::filesystem::path logs_dir,
                      std::filesystem::path icons_dir);
        ~OverlayWindow();

        void Start();
        void Stop();
        void SetSourceLabel(std::string label);

      private:
        void ThreadMain();
        std::string GetSourceLabel() const;

        const MetricStore& m_store;
        const std::atomic<bool>& m_bridge_active;
        BaseAliasStore& m_aliases;
        std::filesystem::path m_logs_dir;
        std::filesystem::path m_icons_dir;

        mutable std::mutex m_source_label_mutex;
        std::string m_source_label;

        std::atomic<bool> m_running{false};
        std::thread m_thread;
    };
} // namespace LoggingTracker
