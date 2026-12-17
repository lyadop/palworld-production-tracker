#pragma once

#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace LoggingTracker
{
    struct MetricRow
    {
        double epoch_sec{0.0};
        std::string base_camp_id;
        std::string facility_category;
        std::string map_object_id;
        std::string item_id;
        int64_t current_stock{0};
        int64_t produced_delta{0};
        int64_t produced_total{0};
        double rate_per_sec{0.0};
    };

    enum class MetricMode
    {
        RatePerMin = 0,
        CumulativeTotal = 1,
        CurrentStock = 2,
    };

    enum class SortMode
    {
        CategoryName = 0,
        Rate1mDesc = 1,
        Rate5mDesc = 2,
    };

    struct FilterOptions
    {
        std::string base_camp_id; // Empty means all bases
        std::string category;     // Empty means all categories
        double window_sec{300.0}; // Plot X-axis window in seconds
        double smooth_sec{60.0};  // Moving-average window for items/min
        size_t max_plot_points{300};
        MetricMode mode{MetricMode::RatePerMin};
        bool aggregate_bases{true}; // When base_camp_id is empty, sum across all bases per (category, item_id)
        SortMode sort_mode{SortMode::CategoryName};
        double idle_demote_sec{300.0}; // 0.0 disables idle demotion
        bool include_power{false};     // Opt-in visibility for category == "power"

        bool operator==(const FilterOptions&) const = default;
    };

    struct PlotSeries
    {
        std::string label;
        std::string base_camp_id;
        std::string category;
        std::string item_id;
        std::vector<double> rel_times; // Seconds relative to latest timestamp (e.g. -300..0)
        std::vector<double> values;
    };

    struct SummaryRow
    {
        std::string base_camp_id;
        std::string category;
        std::string item_id;
        int64_t current_stock{0};
        int64_t produced_total{0};
        double rate_per_min_1m{0.0};
        double rate_per_min_5m{0.0};
        double last_produced_epoch{-1.0};
        bool is_idle{false};
    };

    struct DashboardSnapshot
    {
        uint64_t revision{0};
        double latest_epoch_sec{0.0};
        uint64_t total_rows_ingested{0};
        std::vector<std::string> base_camp_ids;
        std::vector<std::string> categories;
        std::vector<PlotSeries> series;
        std::vector<SummaryRow> summary;
    };

    class MetricStore
    {
      public:
        explicit MetricStore(size_t max_samples_per_series = 3600);

        void PushRow(const MetricRow& row);
        void Clear();
        uint64_t GetRevision() const;
        DashboardSnapshot BuildSnapshot(const FilterOptions& filter) const;
        size_t ExportCsv(const std::filesystem::path& out_path, bool include_power = true) const;

        static bool CompareSummaryRows(const SummaryRow& a,
                                       const SummaryRow& b,
                                       SortMode sort_mode,
                                       bool demote_idle);

      private:
        struct Sample
        {
            double epoch_sec{0.0};
            int64_t stock{0};
            int64_t delta{0};
            int64_t total{0};
            double rate_per_sec{0.0};
        };

        struct SeriesBuffer
        {
            std::string base_camp_id;
            std::string category;
            std::string map_object_id;
            std::string item_id;
            double last_produced_epoch{-1.0};
            std::deque<Sample> samples;
        };

        static double ComputeWindowRatePerMin(const std::deque<Sample>& samples,
                                              size_t end_idx,
                                              double window_sec,
                                              double ref_epoch_sec);
        static void DownsampleSeries(PlotSeries& ps, size_t max_points, MetricMode mode);

        mutable std::mutex m_mutex;
        size_t m_max_samples;
        uint64_t m_revision{0};
        uint64_t m_total_rows{0};
        double m_latest_epoch{0.0};
        std::map<std::string, SeriesBuffer> m_series;
        std::set<std::string> m_bases;
        std::set<std::string> m_categories;
    };
} // namespace LoggingTracker
