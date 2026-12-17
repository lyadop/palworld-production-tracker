#include "metric_store.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace LoggingTracker
{
    namespace
    {
        std::string EscapeCsvField(const std::string& field)
        {
            if (field.find_first_of(",\"\r\n") == std::string::npos)
            {
                return field;
            }
            std::string escaped;
            escaped.reserve(field.size() + 2);
            escaped.push_back('"');
            for (char ch : field)
            {
                if (ch == '"')
                {
                    escaped.push_back('"');
                }
                escaped.push_back(ch);
            }
            escaped.push_back('"');
            return escaped;
        }
    } // namespace
    MetricStore::MetricStore(size_t max_samples_per_series)
        : m_max_samples(max_samples_per_series)
    {
    }

    void MetricStore::Clear()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_series.clear();
        m_bases.clear();
        m_categories.clear();
        m_total_rows = 0;
        m_latest_epoch = 0.0;
        ++m_revision;
    }

    uint64_t MetricStore::GetRevision() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_revision;
    }

    void MetricStore::PushRow(const MetricRow& row)
    {
        if (!std::isfinite(row.epoch_sec) || row.epoch_sec < 0.0)
        {
            return;
        }
        const double safe_rate = std::isfinite(row.rate_per_sec) ? row.rate_per_sec : 0.0;

        std::lock_guard<std::mutex> lock(m_mutex);

        const std::string key = row.base_camp_id + "|" + row.facility_category + "|" + row.item_id;
        auto& buf = m_series[key];
        if (buf.item_id.empty())
        {
            buf.base_camp_id = row.base_camp_id;
            buf.category = row.facility_category;
            buf.map_object_id = row.map_object_id;
            buf.item_id = row.item_id;
        }
        else if (buf.map_object_id.empty() && !row.map_object_id.empty())
        {
            buf.map_object_id = row.map_object_id;
        }

        // Preserve monotonic non-decreasing timestamps per series (guards against NTP/multi-state skew)
        const double effective_epoch = (!buf.samples.empty() && row.epoch_sec < buf.samples.back().epoch_sec)
            ? buf.samples.back().epoch_sec
            : row.epoch_sec;

        // Merge duplicate rows with the same timestamp (e.g. same-second flushes)
        if (!buf.samples.empty() && std::abs(buf.samples.back().epoch_sec - effective_epoch) < 0.001)
        {
            auto& last = buf.samples.back();
            last.stock = row.current_stock;
            last.delta += row.produced_delta;
            last.total = std::max(last.total, row.produced_total);
            last.rate_per_sec += safe_rate;
        }
        else
        {
            buf.samples.push_back(Sample{
                effective_epoch,
                row.current_stock,
                row.produced_delta,
                row.produced_total,
                safe_rate,
            });
            while (buf.samples.size() > m_max_samples)
            {
                buf.samples.pop_front();
            }
        }

        if (row.produced_delta > 0 && effective_epoch > buf.last_produced_epoch)
        {
            buf.last_produced_epoch = effective_epoch;
        }

        m_bases.insert(row.base_camp_id);
        m_categories.insert(row.facility_category);
        if (effective_epoch > m_latest_epoch)
        {
            m_latest_epoch = effective_epoch;
        }
        ++m_total_rows;
        ++m_revision;
    }

    double MetricStore::ComputeWindowRatePerMin(const std::deque<Sample>& samples,
                                                size_t end_idx,
                                                double window_sec,
                                                double ref_epoch_sec)
    {
        if (samples.empty() || end_idx >= samples.size() || window_sec <= 0.0)
        {
            return 0.0;
        }

        const double end_t = std::max(samples[end_idx].epoch_sec, ref_epoch_sec);
        const double start_cutoff = end_t - window_sec;
        if (samples[end_idx].epoch_sec < start_cutoff)
        {
            return 0.0;
        }

        int64_t sum_delta = 0;
        double earliest_t = samples[end_idx].epoch_sec;

        for (size_t i = end_idx + 1; i-- > 0;)
        {
            if (samples[i].epoch_sec < start_cutoff)
            {
                break;
            }
            sum_delta += samples[i].delta;
            earliest_t = samples[i].epoch_sec;
        }

        // Use at least 10s effective span to avoid huge initial spikes on the first few seconds
        const double observed_span = (end_t - earliest_t) + 1.0;
        const double effective_span = std::max(10.0, std::min(window_sec, observed_span));
        return (static_cast<double>(sum_delta) / effective_span) * 60.0;
    }

    void MetricStore::DownsampleSeries(PlotSeries& ps, size_t max_points, MetricMode mode)
    {
        const size_t n = ps.rel_times.size();
        if (max_points < 2 || n <= max_points)
        {
            return;
        }

        const size_t bucket_size = (n + max_points - 1) / max_points;
        std::vector<double> out_t;
        std::vector<double> out_v;
        out_t.reserve(max_points);
        out_v.reserve(max_points);

        for (size_t start = 0; start < n; start += bucket_size)
        {
            const size_t end = std::min(n, start + bucket_size);
            double t_rep = ps.rel_times[end - 1];
            double v_rep = 0.0;

            if (mode == MetricMode::RatePerMin)
            {
                double sum = 0.0;
                for (size_t i = start; i < end; ++i)
                {
                    sum += ps.values[i];
                }
                v_rep = sum / static_cast<double>(end - start);
            }
            else if (mode == MetricMode::CumulativeTotal)
            {
                v_rep = ps.values[start];
                for (size_t i = start + 1; i < end; ++i)
                {
                    v_rep = std::max(v_rep, ps.values[i]);
                }
            }
            else
            {
                v_rep = ps.values[end - 1];
            }

            out_t.push_back(t_rep);
            out_v.push_back(v_rep);
        }

        ps.rel_times = std::move(out_t);
        ps.values = std::move(out_v);
    }

    bool MetricStore::CompareSummaryRows(const SummaryRow& a,
                                         const SummaryRow& b,
                                         SortMode sort_mode,
                                         bool demote_idle)
    {
        if (demote_idle && a.is_idle != b.is_idle)
        {
            return !a.is_idle;
        }

        const bool a_power = (a.category == "power");
        const bool b_power = (b.category == "power");
        if (a_power != b_power)
        {
            return !a_power;
        }

        constexpr double kEps = 1e-9;
        if (sort_mode == SortMode::Rate1mDesc)
        {
            if (std::abs(a.rate_per_min_1m - b.rate_per_min_1m) > kEps)
            {
                return a.rate_per_min_1m > b.rate_per_min_1m;
            }
            if (std::abs(a.rate_per_min_5m - b.rate_per_min_5m) > kEps)
            {
                return a.rate_per_min_5m > b.rate_per_min_5m;
            }
            if (std::abs(a.last_produced_epoch - b.last_produced_epoch) > kEps)
            {
                return a.last_produced_epoch > b.last_produced_epoch;
            }
        }
        else if (sort_mode == SortMode::Rate5mDesc)
        {
            if (std::abs(a.rate_per_min_5m - b.rate_per_min_5m) > kEps)
            {
                return a.rate_per_min_5m > b.rate_per_min_5m;
            }
            if (std::abs(a.rate_per_min_1m - b.rate_per_min_1m) > kEps)
            {
                return a.rate_per_min_1m > b.rate_per_min_1m;
            }
            if (std::abs(a.last_produced_epoch - b.last_produced_epoch) > kEps)
            {
                return a.last_produced_epoch > b.last_produced_epoch;
            }
        }

        if (a.base_camp_id != b.base_camp_id)
        {
            return a.base_camp_id < b.base_camp_id;
        }
        if (a.category != b.category)
        {
            return a.category < b.category;
        }
        return a.item_id < b.item_id;
    }

    DashboardSnapshot MetricStore::BuildSnapshot(const FilterOptions& filter) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        DashboardSnapshot snap;
        snap.revision = m_revision;
        snap.latest_epoch_sec = m_latest_epoch;
        snap.total_rows_ingested = m_total_rows;
        std::set<std::string> visible_bases;
        for (const auto& [key, buf] : m_series)
        {
            if (!filter.include_power && buf.category == "power")
            {
                continue;
            }
            if (!buf.samples.empty())
            {
                visible_bases.insert(buf.base_camp_id);
            }
        }
        snap.base_camp_ids.assign(visible_bases.begin(), visible_bases.end());
        snap.categories.clear();
        for (const auto& cat : m_categories)
        {
            if (!filter.include_power && cat == "power")
            {
                continue;
            }
            snap.categories.push_back(cat);
        }

        if (m_series.empty())
        {
            return snap;
        }

        const double min_epoch = m_latest_epoch - filter.window_sec;
        const bool aggregate = filter.base_camp_id.empty() && filter.aggregate_bases;
        const bool multi_base = m_bases.size() > 1 && filter.base_camp_id.empty() && !aggregate;
        const bool demote_idle = filter.idle_demote_sec > 0.0;

        auto finalize_order = [&]() {
            if (snap.summary.size() <= 1)
            {
                return;
            }
            std::stable_sort(snap.summary.begin(), snap.summary.end(), [&](const SummaryRow& a, const SummaryRow& b) {
                return CompareSummaryRows(a, b, filter.sort_mode, demote_idle);
            });
            if (snap.series.size() <= 1)
            {
                return;
            }
            std::map<std::string, size_t> rank;
            for (size_t i = 0; i < snap.summary.size(); ++i)
            {
                const auto& r = snap.summary[i];
                rank[r.base_camp_id + "|" + r.category + "|" + r.item_id] = i;
            }
            std::stable_sort(snap.series.begin(), snap.series.end(), [&](const PlotSeries& a, const PlotSeries& b) {
                const auto ia = rank.find(a.base_camp_id + "|" + a.category + "|" + a.item_id);
                const auto ib = rank.find(b.base_camp_id + "|" + b.category + "|" + b.item_id);
                const size_t ra = (ia != rank.end()) ? ia->second : snap.summary.size();
                const size_t rb = (ib != rank.end()) ? ib->second : snap.summary.size();
                return ra < rb;
            });
        };

        struct EvaluatedSeries
        {
            std::vector<double> rel_times;
            std::vector<double> values;
            bool has_carry{false};
            double carry_rel_t{0.0};
            double carry_val{0.0};
        };

        auto evaluate_buffer = [&](const SeriesBuffer& buf) -> EvaluatedSeries {
            EvaluatedSeries ev;
            const size_t n = buf.samples.size();
            ev.rel_times.reserve(n);
            ev.values.reserve(n);

            size_t win_left = 0;
            int64_t win_delta = 0;

            for (size_t i = 0; i < n; ++i)
            {
                const auto& s = buf.samples[i];
                if (filter.mode == MetricMode::RatePerMin && filter.smooth_sec > 0.0)
                {
                    win_delta += s.delta;
                    const double start_cutoff = s.epoch_sec - filter.smooth_sec;
                    while (win_left < i && buf.samples[win_left].epoch_sec < start_cutoff)
                    {
                        win_delta -= buf.samples[win_left].delta;
                        ++win_left;
                    }
                }

                double val = 0.0;
                switch (filter.mode)
                {
                    case MetricMode::RatePerMin:
                        if (filter.smooth_sec > 0.0)
                        {
                            const double observed_span = (s.epoch_sec - buf.samples[win_left].epoch_sec) + 1.0;
                            const double effective_span = std::max(10.0, std::min(filter.smooth_sec, observed_span));
                            val = (static_cast<double>(win_delta) / effective_span) * 60.0;
                        }
                        break;
                    case MetricMode::CumulativeTotal:
                        val = static_cast<double>(s.total);
                        break;
                    case MetricMode::CurrentStock:
                        val = static_cast<double>(s.stock);
                        break;
                }

                const double rel_t = s.epoch_sec - m_latest_epoch;
                if (s.epoch_sec < min_epoch)
                {
                    ev.has_carry = true;
                    ev.carry_rel_t = rel_t;
                    ev.carry_val = val;
                    continue;
                }
                ev.rel_times.push_back(rel_t);
                ev.values.push_back(val);
            }
            return ev;
        };

        if (aggregate)
        {
            std::map<std::string, std::vector<const SeriesBuffer*>> groups;
            for (const auto& [key, buf] : m_series)
            {
                if (!filter.include_power && buf.category == "power")
                {
                    continue;
                }
                if (!filter.category.empty() && buf.category != filter.category)
                {
                    continue;
                }
                if (buf.samples.empty())
                {
                    continue;
                }
                groups[buf.category + "|" + buf.item_id].push_back(&buf);
            }

            for (const auto& [gkey, bufs] : groups)
            {
                const auto* first = bufs.front();
                PlotSeries ps;
                ps.base_camp_id.clear();
                ps.category = first->category;
                ps.item_id = first->item_id;
                ps.label = first->item_id + " (" + first->category + ")";

                if (bufs.size() == 1)
                {
                    auto ev = evaluate_buffer(*first);
                    ps.rel_times = std::move(ev.rel_times);
                    ps.values = std::move(ev.values);
                }
                else
                {
                    const size_t k = bufs.size();
                    std::vector<EvaluatedSeries> evals;
                    evals.reserve(k);
                    std::vector<size_t> cursors(k, 0);
                    std::vector<bool> has_cur(k, false);
                    std::vector<double> cur_rel_t(k, 0.0);
                    std::vector<double> cur_val(k, 0.0);
                    size_t approx_pts = 0;

                    for (size_t b = 0; b < k; ++b)
                    {
                        evals.push_back(evaluate_buffer(*bufs[b]));
                        approx_pts += evals[b].rel_times.size();
                        if (evals[b].has_carry)
                        {
                            has_cur[b] = true;
                            cur_rel_t[b] = evals[b].carry_rel_t;
                            cur_val[b] = evals[b].carry_val;
                        }
                    }

                    ps.rel_times.reserve(approx_pts);
                    ps.values.reserve(approx_pts);

                    while (true)
                    {
                        double min_t = 0.0;
                        bool found = false;
                        for (size_t b = 0; b < k; ++b)
                        {
                            if (cursors[b] < evals[b].rel_times.size())
                            {
                                const double t = evals[b].rel_times[cursors[b]];
                                if (!found || t < min_t)
                                {
                                    min_t = t;
                                    found = true;
                                }
                            }
                        }
                        if (!found)
                        {
                            break;
                        }

                        for (size_t b = 0; b < k; ++b)
                        {
                            while (cursors[b] < evals[b].rel_times.size() &&
                                   evals[b].rel_times[cursors[b]] <= min_t + 0.001)
                            {
                                has_cur[b] = true;
                                cur_rel_t[b] = evals[b].rel_times[cursors[b]];
                                cur_val[b] = evals[b].values[cursors[b]];
                                ++cursors[b];
                            }
                        }

                        double sum_val = 0.0;
                        for (size_t b = 0; b < k; ++b)
                        {
                            if (!has_cur[b])
                            {
                                continue;
                            }
                            if (filter.mode == MetricMode::RatePerMin &&
                                filter.smooth_sec > 0.0 &&
                                (min_t - cur_rel_t[b]) > filter.smooth_sec)
                            {
                                continue;
                            }
                            sum_val += cur_val[b];
                        }

                        ps.rel_times.push_back(min_t);
                        ps.values.push_back(sum_val);
                    }
                }

                if (!ps.rel_times.empty())
                {
                    DownsampleSeries(ps, filter.max_plot_points, filter.mode);
                    snap.series.push_back(std::move(ps));
                }

                SummaryRow sr;
                sr.base_camp_id.clear();
                sr.category = first->category;
                sr.item_id = first->item_id;
                for (const auto* buf : bufs)
                {
                    const auto& latest = buf->samples.back();
                    sr.current_stock += latest.stock;
                    sr.produced_total += latest.total;
                    sr.rate_per_min_1m += ComputeWindowRatePerMin(buf->samples, buf->samples.size() - 1, 60.0, m_latest_epoch);
                    sr.rate_per_min_5m += ComputeWindowRatePerMin(buf->samples, buf->samples.size() - 1, 300.0, m_latest_epoch);
                    if (buf->last_produced_epoch > sr.last_produced_epoch)
                    {
                        sr.last_produced_epoch = buf->last_produced_epoch;
                    }
                }
                sr.is_idle = demote_idle &&
                             (sr.last_produced_epoch < 0.0 ||
                              (m_latest_epoch - sr.last_produced_epoch) >= filter.idle_demote_sec);
                snap.summary.push_back(std::move(sr));
            }

            finalize_order();
            return snap;
        }

        for (const auto& [key, buf] : m_series)
        {
            if (!filter.include_power && buf.category == "power")
            {
                continue;
            }
            if (!filter.base_camp_id.empty() && buf.base_camp_id != filter.base_camp_id)
            {
                continue;
            }
            if (!filter.category.empty() && buf.category != filter.category)
            {
                continue;
            }
            if (buf.samples.empty())
            {
                continue;
            }

            PlotSeries ps;
            ps.base_camp_id = buf.base_camp_id;
            ps.category = buf.category;
            ps.item_id = buf.item_id;
            if (multi_base)
            {
                const std::string short_base = buf.base_camp_id.size() > 8
                    ? buf.base_camp_id.substr(0, 8)
                    : buf.base_camp_id;
                ps.label = buf.item_id + " [" + buf.category + " @ " + short_base + "]";
            }
            else
            {
                ps.label = buf.item_id + " (" + buf.category + ")";
            }

            auto ev = evaluate_buffer(buf);
            ps.rel_times = std::move(ev.rel_times);
            ps.values = std::move(ev.values);

            if (!ps.rel_times.empty())
            {
                DownsampleSeries(ps, filter.max_plot_points, filter.mode);
                snap.series.push_back(std::move(ps));
            }

            const size_t n = buf.samples.size();
            const auto& latest = buf.samples.back();
            SummaryRow sr;
            sr.base_camp_id = buf.base_camp_id;
            sr.category = buf.category;
            sr.item_id = buf.item_id;
            sr.current_stock = latest.stock;
            sr.produced_total = latest.total;
            sr.rate_per_min_1m = ComputeWindowRatePerMin(buf.samples, n - 1, 60.0, m_latest_epoch);
            sr.rate_per_min_5m = ComputeWindowRatePerMin(buf.samples, n - 1, 300.0, m_latest_epoch);
            sr.last_produced_epoch = buf.last_produced_epoch;
            sr.is_idle = demote_idle &&
                         (sr.last_produced_epoch < 0.0 ||
                          (m_latest_epoch - sr.last_produced_epoch) >= filter.idle_demote_sec);
            snap.summary.push_back(std::move(sr));
        }

        finalize_order();
        return snap;
    }

    size_t MetricStore::ExportCsv(const std::filesystem::path& out_path, bool include_power) const
    {
        struct ExportEntry
        {
            double epoch_sec;
            std::string base_camp_id;
            std::string category;
            std::string map_object_id;
            std::string item_id;
            int64_t stock;
            int64_t delta;
            int64_t total;
            double rate_per_sec;
        };

        std::vector<ExportEntry> entries;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            size_t total_samples = 0;
            for (const auto& [key, buf] : m_series)
            {
                if (!include_power && buf.category == "power")
                {
                    continue;
                }
                total_samples += buf.samples.size();
            }
            entries.reserve(total_samples);
            for (const auto& [key, buf] : m_series)
            {
                if (!include_power && buf.category == "power")
                {
                    continue;
                }
                for (const auto& s : buf.samples)
                {
                    entries.push_back(ExportEntry{
                        s.epoch_sec,
                        buf.base_camp_id,
                        buf.category,
                        buf.map_object_id,
                        buf.item_id,
                        s.stock,
                        s.delta,
                        s.total,
                        s.rate_per_sec,
                    });
                }
            }
        }

        std::error_code ec;
        if (out_path.has_parent_path())
        {
            std::filesystem::create_directories(out_path.parent_path(), ec);
        }

        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
        {
            return 0;
        }

        std::stable_sort(entries.begin(), entries.end(), [](const ExportEntry& a, const ExportEntry& b) {
            return a.epoch_sec < b.epoch_sec;
        });

        out << "timestamp,base_camp_id,facility_category,map_object_id,item_id,current_stock,produced_delta,produced_total,rate_per_sec\n";
        out << std::fixed << std::setprecision(3);

        for (const auto& e : entries)
        {
            const std::time_t tt = static_cast<std::time_t>(e.epoch_sec);
            std::tm tm_val{};
            char ts_buf[32]{};
            if (localtime_s(&tm_val, &tt) != 0 ||
                std::strftime(ts_buf, sizeof(ts_buf), "%Y-%m-%d %H:%M:%S", &tm_val) == 0)
            {
                std::snprintf(ts_buf, sizeof(ts_buf), "1970-01-01 00:00:00");
            }

            out << ts_buf << ','
                << EscapeCsvField(e.base_camp_id) << ','
                << EscapeCsvField(e.category) << ','
                << EscapeCsvField(e.map_object_id) << ','
                << EscapeCsvField(e.item_id) << ','
                << e.stock << ','
                << e.delta << ','
                << e.total << ','
                << e.rate_per_sec << '\n';
        }

        return entries.size();
    }
} // namespace LoggingTracker
