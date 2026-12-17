#include "base_alias.hpp"
#include "dashboard_settings.hpp"
#include "metric_store.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #cond);         \
            std::abort();                                                                          \
        }                                                                                          \
    } while (false)

int main()
{
    // Test 2: 3,600-point (1-hour) downsampling <= 300 points
    LoggingTracker::MetricStore ds_store(3600);
    for (int i = 0; i < 3600; ++i)
    {
        LoggingTracker::MetricRow r;
        r.epoch_sec = 1700000000.0 + i;
        r.base_camp_id = "base_alpha";
        r.facility_category = "logging";
        r.map_object_id = "LoggingSite";
        r.item_id = "Wood";
        r.current_stock = i % 50;
        r.produced_delta = (i % 6 == 0) ? 1 : 0; // 10/min
        r.produced_total = (i / 6) + 1;
        r.rate_per_sec = static_cast<double>(r.produced_delta);
        ds_store.PushRow(r);
    }
    LoggingTracker::FilterOptions ds_filter;
    ds_filter.window_sec = 3600.0;
    ds_filter.max_plot_points = 300;
    const auto ds_snap = ds_store.BuildSnapshot(ds_filter);
    CHECK(ds_snap.series.size() == 1);
    CHECK(ds_snap.series[0].rel_times.size() <= 300);
    std::printf("[Test 2] 3600 samples downsampled to %zu points (rate1m=%.2f/min)\n",
                ds_snap.series[0].rel_times.size(),
                ds_snap.summary[0].rate_per_min_1m);

    // Test 3: BaseAliasStore persistence
    const auto tmp_ini = std::filesystem::temp_directory_path() / "lt_test_bases.ini";
    {
        LoggingTracker::BaseAliasStore aliases(tmp_ini);
        CHECK(aliases.GetDisplayName("guid_a") == "Base 1");
        aliases.SetAlias("guid_a", "Main Wood Base");
        CHECK(aliases.GetDisplayName("guid_a") == "Main Wood Base");
    }
    {
        LoggingTracker::BaseAliasStore reloaded(tmp_ini);
        CHECK(reloaded.GetDisplayName("guid_a") == "Main Wood Base");
    }
    std::filesystem::remove(tmp_ini);
    std::printf("[Test 3] BaseAliasStore persistence OK\n");

    // Test 4: ExportCsv
    const auto tmp_csv = std::filesystem::temp_directory_path() / "lt_test_export.csv";
    const size_t exported = ds_store.ExportCsv(tmp_csv);
    CHECK(exported == 3600);
    std::filesystem::remove(tmp_csv);
    std::printf("[Test 4] ExportCsv OK (%zu rows)\n", exported);

    // Test 5: Converting category multi-item & category filtering
    LoggingTracker::MetricStore conv_store(3600);
    for (int i = 0; i < 60; ++i)
    {
        LoggingTracker::MetricRow r1;
        r1.epoch_sec = 1700001000.0 + i;
        r1.base_camp_id = "base_alpha";
        r1.facility_category = "converting";
        r1.map_object_id = "BlastFurnace";
        r1.item_id = (i < 30) ? "CopperIngot" : "IronIngot";
        r1.current_stock = (i % 10);
        r1.produced_delta = 1;
        r1.produced_total = (i < 30) ? (i + 1) : (i - 29);
        r1.rate_per_sec = 1.0;
        conv_store.PushRow(r1);

        LoggingTracker::MetricRow r2;
        r2.epoch_sec = 1700001000.0 + i;
        r2.base_camp_id = "base_alpha";
        r2.facility_category = "logging";
        r2.map_object_id = "LoggingSite";
        r2.item_id = "Wood";
        r2.current_stock = 10;
        r2.produced_delta = 2;
        r2.produced_total = (i + 1) * 2;
        r2.rate_per_sec = 2.0;
        conv_store.PushRow(r2);
    }
    LoggingTracker::FilterOptions conv_filter;
    conv_filter.category = "converting";
    conv_filter.window_sec = 300.0;
    const auto conv_snap = conv_store.BuildSnapshot(conv_filter);
    CHECK(conv_snap.categories.size() == 2);
    CHECK(conv_snap.series.size() == 2);
    CHECK(conv_snap.summary.size() == 2);
    std::printf("[Test 5] Converting category filter OK (categories=%zu, series=%zu)\n",
                conv_snap.categories.size(),
                conv_snap.series.size());

    // Test 6: Idle item rate decay relative to global latest_epoch_sec
    {
        LoggingTracker::MetricStore idle_store(3600);
        for (int t = 0; t <= 10; ++t)
        {
            LoggingTracker::MetricRow a;
            a.epoch_sec = 1700002000.0 + t;
            a.base_camp_id = "base_idle";
            a.facility_category = "logging_mining";
            a.map_object_id = "LoggingSite";
            a.item_id = "Wood";
            a.current_stock = t + 1;
            a.produced_delta = 1;
            a.produced_total = t + 1;
            a.rate_per_sec = 1.0;
            idle_store.PushRow(a);
        }
        for (int t = 0; t <= 120; ++t)
        {
            LoggingTracker::MetricRow b;
            b.epoch_sec = 1700002000.0 + t;
            b.base_camp_id = "base_idle";
            b.facility_category = "logging_mining";
            b.map_object_id = "MiningSite";
            b.item_id = "Stone";
            b.current_stock = t + 1;
            b.produced_delta = 1;
            b.produced_total = t + 1;
            b.rate_per_sec = 1.0;
            idle_store.PushRow(b);
        }

        LoggingTracker::FilterOptions f;
        f.window_sec = 300.0;
        const auto s = idle_store.BuildSnapshot(f);
        bool checked_wood = false;
        bool checked_stone = false;
        for (const auto& row : s.summary)
        {
            if (row.item_id == "Wood")
            {
                // Last Wood sample at t=10, global latest at t=120 -> 1m rate must be 0.0
                CHECK(std::abs(row.rate_per_min_1m) < 1e-9);
                // 5m rate: 11 items over (120 - 0 + 1) = 121s -> 11 / 121 * 60
                const double expected_5m = (11.0 / 121.0) * 60.0;
                CHECK(std::abs(row.rate_per_min_5m - expected_5m) < 1e-6);
                checked_wood = true;
            }
            else if (row.item_id == "Stone")
            {
                CHECK(row.rate_per_min_1m > 55.0);
                checked_stone = true;
            }
        }
        CHECK(checked_wood && checked_stone);
        std::printf("[Test 6] Idle item rate decay OK\n");
    }

    // Test 7: Sliding-window O(N) RatePerMin matches brute-force reference across window boundaries
    {
        LoggingTracker::MetricStore sw_store(3600);
        const std::vector<std::pair<double, int64_t>> pts = {
            {1000.0, 2}, {1005.0, 3}, {1019.0, 1}, {1040.0, 4},
            {1060.0, 2}, {1075.0, 5}, {1100.0, 1}, {1125.0, 6},
            {1160.0, 3}, {1180.0, 2}, {1200.0, 4},
        };
        int64_t tot = 0;
        for (const auto& [t, d] : pts)
        {
            tot += d;
            LoggingTracker::MetricRow r;
            r.epoch_sec = t;
            r.base_camp_id = "base_sw";
            r.facility_category = "logging_mining";
            r.map_object_id = "Site";
            r.item_id = "CopperOre";
            r.current_stock = tot;
            r.produced_delta = d;
            r.produced_total = tot;
            r.rate_per_sec = static_cast<double>(d);
            sw_store.PushRow(r);
        }

        LoggingTracker::FilterOptions f;
        f.window_sec = 100.0; // min_epoch = 1100.0, but smooth_sec=60 must include samples before 1100.0
        f.smooth_sec = 60.0;
        f.max_plot_points = 300;
        f.mode = LoggingTracker::MetricMode::RatePerMin;

        const auto snap_sw = sw_store.BuildSnapshot(f);
        CHECK(snap_sw.series.size() == 1);
        const auto& ser = snap_sw.series[0];

        size_t out_idx = 0;
        for (size_t i = 0; i < pts.size(); ++i)
        {
            if (pts[i].first < 1100.0)
            {
                continue;
            }
            const double end_t = pts[i].first;
            const double cutoff = end_t - 60.0;
            int64_t sum_d = 0;
            double earliest = end_t;
            for (size_t j = i + 1; j-- > 0;)
            {
                if (pts[j].first < cutoff)
                {
                    break;
                }
                sum_d += pts[j].second;
                earliest = pts[j].first;
            }
            const double span = std::max(10.0, std::min(60.0, (end_t - earliest) + 1.0));
            const double expected = (static_cast<double>(sum_d) / span) * 60.0;
            CHECK(out_idx < ser.values.size());
            CHECK(std::abs(ser.values[out_idx] - expected) < 1e-9);
            ++out_idx;
        }
        CHECK(out_idx == ser.values.size());
        std::printf("[Test 7] Sliding-window O(N) equivalence OK (%zu points verified)\n", out_idx);
    }

    // Test 8: ExportCsv escaping, >512-byte fields, and concurrent PushRow safety
    {
        LoggingTracker::MetricStore exp_store(3600);
        const std::string long_id(600, 'X');
        LoggingTracker::MetricRow r;
        r.epoch_sec = 1700003000.0;
        r.base_camp_id = "base,with,\"quotes\"";
        r.facility_category = "logging_mining";
        r.map_object_id = long_id;
        r.item_id = "Chromium";
        r.current_stock = 12;
        r.produced_delta = 3;
        r.produced_total = 15;
        r.rate_per_sec = 0.5;
        exp_store.PushRow(r);

        std::atomic<bool> stop_writer{false};
        std::thread writer([&]() {
            for (int i = 1; i <= 200 && !stop_writer.load(); ++i)
            {
                LoggingTracker::MetricRow w = r;
                w.epoch_sec = 1700003000.0 + i;
                w.produced_total = 15 + i;
                exp_store.PushRow(w);
            }
        });

        const auto tmp_csv2 = std::filesystem::temp_directory_path() / "lt_test_export_escaped.csv";
        const size_t n_written = exp_store.ExportCsv(tmp_csv2);
        stop_writer.store(true);
        writer.join();

        CHECK(n_written >= 1);
        std::ifstream in(tmp_csv2);
        std::string header;
        std::string first_line;
        std::getline(in, header);
        std::getline(in, first_line);
        in.close();
        std::filesystem::remove(tmp_csv2);

        CHECK(first_line.find("\"base,with,\"\"quotes\"\"\"") != std::string::npos);
        CHECK(first_line.find(long_id) != std::string::npos);
        std::printf("[Test 8] ExportCsv escaping, >512B fields, and concurrent PushRow OK\n");
    }

    // Test 10: BaseAliasStore multi-threaded shared consistency
    {
        const auto tmp_ini2 = std::filesystem::temp_directory_path() / "lt_test_bases_mt.ini";
        std::filesystem::remove(tmp_ini2);
        LoggingTracker::BaseAliasStore shared_aliases(tmp_ini2);

        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t)
        {
            threads.emplace_back([&, t]() {
                for (int i = 0; i < 50; ++i)
                {
                    const std::string id = "guid_" + std::to_string(i % 5);
                    if (t == 0 && (i % 10 == 0))
                    {
                        shared_aliases.SetAlias(id, "Renamed_" + std::to_string(i % 5));
                    }
                    const std::string name = shared_aliases.GetDisplayName(id);
                    CHECK(!name.empty());
                }
            });
        }
        for (auto& th : threads)
        {
            th.join();
        }
        shared_aliases.SetAlias("guid_shared", "Shared Mining Base");
        CHECK(shared_aliases.GetDisplayName("guid_shared") == "Shared Mining Base");
        std::filesystem::remove(tmp_ini2);
        std::printf("[Test 10] BaseAliasStore multi-threaded shared consistency OK\n");
    }

    // Test 11: MetricStore rejects NaN/Inf/negative epochs and clamps out-of-order timestamps
    {
        LoggingTracker::MetricStore safe_store(3600);
        LoggingTracker::MetricRow base_row;
        base_row.base_camp_id = "base_safe";
        base_row.facility_category = "logging_mining";
        base_row.map_object_id = "Site";
        base_row.item_id = "Wood";
        base_row.current_stock = 10;
        base_row.produced_delta = 2;
        base_row.produced_total = 2;
        base_row.rate_per_sec = 1.0;

        // Invalid epochs must be rejected
        LoggingTracker::MetricRow nan_row = base_row;
        nan_row.epoch_sec = std::numeric_limits<double>::quiet_NaN();
        safe_store.PushRow(nan_row);

        LoggingTracker::MetricRow inf_row = base_row;
        inf_row.epoch_sec = std::numeric_limits<double>::infinity();
        safe_store.PushRow(inf_row);

        LoggingTracker::MetricRow neg_row = base_row;
        neg_row.epoch_sec = -10.0;
        safe_store.PushRow(neg_row);
        CHECK(safe_store.GetRevision() == 0);

        // Valid sample + out-of-order sample + NaN rate_per_sec
        LoggingTracker::MetricRow r1 = base_row;
        r1.epoch_sec = 1700005000.0;
        r1.rate_per_sec = std::numeric_limits<double>::quiet_NaN();
        safe_store.PushRow(r1);

        LoggingTracker::MetricRow r2 = base_row;
        r2.epoch_sec = 1700004990.0; // Earlier than r1 -> clamped/merged into r1
        r2.produced_delta = 3;
        r2.produced_total = 5;
        safe_store.PushRow(r2);

        LoggingTracker::MetricRow r3 = base_row;
        r3.epoch_sec = 1700005010.0;
        r3.produced_delta = 5;
        r3.produced_total = 10;
        safe_store.PushRow(r3);

        LoggingTracker::FilterOptions f;
        f.window_sec = 300.0;
        const auto s = safe_store.BuildSnapshot(f);
        CHECK(s.series.size() == 1);
        CHECK(s.series[0].rel_times.size() == 2);
        CHECK(s.series[0].rel_times[0] <= s.series[0].rel_times[1]);
        CHECK(s.summary.size() == 1);
        CHECK(s.summary[0].produced_total == 10);

        const auto tmp_safe_csv = std::filesystem::temp_directory_path() / "lt_test_safe_export.csv";
        const size_t n_exp = safe_store.ExportCsv(tmp_safe_csv);
        CHECK(n_exp == 2);
        std::filesystem::remove(tmp_safe_csv);
        std::printf("[Test 11] MetricStore NaN/Inf/out-of-order timestamp safety OK\n");
    }

    // Test 13: Multi-base total aggregation vs per-base split vs single-base filter
    {
        LoggingTracker::MetricStore mb_store(3600);
        for (int t = 0; t <= 60; ++t)
        {
            LoggingTracker::MetricRow a;
            a.epoch_sec = 1700006000.0 + t;
            a.base_camp_id = "base_a";
            a.facility_category = "logging_mining";
            a.map_object_id = "OilExtractor";
            a.item_id = "CrudeOil";
            a.current_stock = 10 + t;
            a.produced_delta = 1;
            a.produced_total = t + 1;
            a.rate_per_sec = 1.0;
            mb_store.PushRow(a);

            LoggingTracker::MetricRow b;
            b.epoch_sec = 1700006000.0 + t;
            b.base_camp_id = "base_b";
            b.facility_category = "logging_mining";
            b.map_object_id = "OilExtractor";
            b.item_id = "CrudeOil";
            b.current_stock = 20 + t * 2;
            b.produced_delta = 2;
            b.produced_total = (t + 1) * 2;
            b.rate_per_sec = 2.0;
            mb_store.PushRow(b);
        }

        // 1) Total (All Bases) -> aggregated into 1 series / 1 summary row
        LoggingTracker::FilterOptions f_total;
        f_total.window_sec = 300.0;
        f_total.aggregate_bases = true;
        f_total.mode = LoggingTracker::MetricMode::RatePerMin;
        const auto s_total = mb_store.BuildSnapshot(f_total);
        CHECK(s_total.base_camp_ids.size() == 2);
        CHECK(s_total.series.size() == 1);
        CHECK(s_total.summary.size() == 1);
        CHECK(s_total.summary[0].base_camp_id.empty());
        CHECK(s_total.summary[0].current_stock == (10 + 60) + (20 + 120));
        CHECK(s_total.summary[0].produced_total == 61 + 122);
        CHECK(s_total.summary[0].rate_per_min_1m > 170.0);
        CHECK(!s_total.series[0].values.empty());
        CHECK(s_total.series[0].values.back() > 170.0);

        // CurrentStock aggregation check
        f_total.mode = LoggingTracker::MetricMode::CurrentStock;
        const auto s_stock = mb_store.BuildSnapshot(f_total);
        CHECK(s_stock.series.size() == 1);
        CHECK(std::abs(s_stock.series[0].values.back() - 210.0) < 1e-6);

        // 2) All Bases (Per Base) -> split into 2 series / 2 summary rows
        LoggingTracker::FilterOptions f_split;
        f_split.window_sec = 300.0;
        f_split.aggregate_bases = false;
        const auto s_split = mb_store.BuildSnapshot(f_split);
        CHECK(s_split.series.size() == 2);
        CHECK(s_split.summary.size() == 2);
        CHECK(std::abs((s_split.summary[0].rate_per_min_1m + s_split.summary[1].rate_per_min_1m) -
                       s_total.summary[0].rate_per_min_1m) < 1e-6);

        // 3) Single base filter -> only base_a
        LoggingTracker::FilterOptions f_single;
        f_single.base_camp_id = "base_a";
        f_single.window_sec = 300.0;
        f_single.aggregate_bases = false;
        const auto s_single = mb_store.BuildSnapshot(f_single);
        CHECK(s_single.series.size() == 1);
        CHECK(s_single.summary.size() == 1);
        CHECK(s_single.summary[0].base_camp_id == "base_a");
        CHECK(s_single.summary[0].current_stock == 70);
        CHECK(s_single.summary[0].produced_total == 61);

        std::printf("[Test 13] Multi-base total aggregation vs per-base split OK\n");
    }

    // Test 14: Pinned DLL survives FreeLibrary + LoadLibrary without invalidating cached C callback pointers
    {
        wchar_t exe_buf[MAX_PATH]{};
        const DWORD exe_len = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
        CHECK(exe_len > 0 && exe_len < MAX_PATH);
        const std::filesystem::path dll_path =
            std::filesystem::path(exe_buf).parent_path() / L"test_pinned_bridge_dll.dll";
        CHECK(std::filesystem::exists(dll_path));

        using StartFn = bool(__cdecl*)(int);
        using StopFn = void(__cdecl*)();
        using CallbackFn = int(__cdecl*)();
        using GetCbFn = CallbackFn(__cdecl*)();

        HMODULE mod1 = LoadLibraryW(dll_path.c_str());
        CHECK(mod1 != nullptr);

        auto start_fn = reinterpret_cast<StartFn>(GetProcAddress(mod1, "test_bridge_start"));
        auto stop_fn = reinterpret_cast<StopFn>(GetProcAddress(mod1, "test_bridge_stop"));
        auto get_cb_fn = reinterpret_cast<GetCbFn>(GetProcAddress(mod1, "test_bridge_get_callback"));
        CHECK(start_fn && stop_fn && get_cb_fn);

        CHECK(start_fn(101));
        CallbackFn cached_cb = get_cb_fn();
        CHECK(cached_cb != nullptr);
        CHECK(cached_cb() == 101);

        // Simulate UE4SS uninstall_mod + FreeLibrary while Lua still holds cached_cb
        stop_fn();
        CHECK(FreeLibrary(mod1) != 0);

        // Must remain mapped and safely report inactive (0) instead of crashing with AV
        CHECK(cached_cb() == 0);

        // Simulate UE4SS LoadLibrary + start_mod: pinned DLL stays at the same base and re-attaches
        HMODULE mod2 = LoadLibraryW(dll_path.c_str());
        CHECK(mod2 == mod1);
        auto start_fn2 = reinterpret_cast<StartFn>(GetProcAddress(mod2, "test_bridge_start"));
        CHECK(start_fn2 && start_fn2(202));
        CHECK(cached_cb() == 202);

        stop_fn();
        CHECK(FreeLibrary(mod2) != 0);
        std::printf("[Test 14] Pinned DLL restart callback safety OK\n");
    }

    // Test 15: Save-switch Clear() purges previous save bases/categories/series cleanly
    {
        LoggingTracker::MetricStore sw_save(3600);
        LoggingTracker::MetricRow save_a;
        save_a.epoch_sec = 1700007000.0;
        save_a.base_camp_id = "save_a_base";
        save_a.facility_category = "smelting";
        save_a.map_object_id = "BlastFurnace";
        save_a.item_id = "CopperIngot";
        save_a.current_stock = 500;
        save_a.produced_delta = 10;
        save_a.produced_total = 500;
        save_a.rate_per_sec = 1.0;
        sw_save.PushRow(save_a);

        const uint64_t rev_before = sw_save.GetRevision();
        sw_save.Clear();
        CHECK(sw_save.GetRevision() > rev_before);

        LoggingTracker::FilterOptions f_empty;
        const auto snap_empty = sw_save.BuildSnapshot(f_empty);
        CHECK(snap_empty.total_rows_ingested == 0);
        CHECK(snap_empty.base_camp_ids.empty());
        CHECK(snap_empty.categories.empty());
        CHECK(snap_empty.series.empty());
        CHECK(snap_empty.summary.empty());

        LoggingTracker::MetricRow save_b;
        save_b.epoch_sec = 1700007010.0;
        save_b.base_camp_id = "save_b_base";
        save_b.facility_category = "logging_mining";
        save_b.map_object_id = "LoggingSite";
        save_b.item_id = "Wood";
        save_b.current_stock = 3;
        save_b.produced_delta = 1;
        save_b.produced_total = 1;
        save_b.rate_per_sec = 0.5;
        sw_save.PushRow(save_b);

        const auto snap_b = sw_save.BuildSnapshot(f_empty);
        CHECK(snap_b.base_camp_ids.size() == 1 && snap_b.base_camp_ids[0] == "save_b_base");
        CHECK(snap_b.categories.size() == 1 && snap_b.categories[0] == "logging_mining");
        CHECK(snap_b.summary.size() == 1 && snap_b.summary[0].item_id == "Wood");
        std::printf("[Test 15] Save-switch MetricStore::Clear() isolation OK\n");
    }

    // Test 16: Sort modes (CategoryName / Rate1mDesc / Rate5mDesc) and idle demotion
    {
        LoggingTracker::MetricStore sort_store(3600);
        const double t0 = 1700008000.0;

        auto push = [&](double t, const char* cat, const char* item, int64_t delta, int64_t total, int64_t stock) {
            LoggingTracker::MetricRow r;
            r.epoch_sec = t;
            r.base_camp_id = "base_sort";
            r.facility_category = cat;
            r.map_object_id = "TestFacility";
            r.item_id = item;
            r.current_stock = stock;
            r.produced_delta = delta;
            r.produced_total = total;
            r.rate_per_sec = static_cast<double>(delta);
            sort_store.PushRow(r);
        };

        // 1) Never produced (stock-only, delta == 0) -> always idle when demotion enabled
        push(t0 + 400.0, "logging_mining", "Coal", 0, 0, 50);

        // 2) Produced early at t0 (idle for 400s at t0+400 -> idle under both 180s and 300s)
        push(t0, "logging_mining", "CopperOre", 5, 5, 5);
        push(t0 + 400.0, "logging_mining", "CopperOre", 0, 5, 5);

        // 3) Produced at t0 + 180 (idle for 220s at t0+400 -> idle under 180s, active under 300s; high 5m burst)
        push(t0 + 180.0, "smelting", "CopperIngot", 100, 100, 100);
        push(t0 + 400.0, "smelting", "CopperIngot", 0, 100, 100);

        // 4) Actively producing at t0 + 390..400 (fast 1m rate, smaller 5m total than CopperIngot)
        push(t0 + 180.0, "logging_mining", "Wood", 0, 0, 0);
        push(t0 + 390.0, "logging_mining", "Wood", 10, 10, 10);
        push(t0 + 400.0, "logging_mining", "Wood", 10, 20, 20);

        // 5) Actively producing at t0 + 395..400 (slower 1m rate than Wood)
        push(t0 + 180.0, "milling_crushing", "Flour", 0, 0, 0);
        push(t0 + 395.0, "milling_crushing", "Flour", 2, 2, 2);
        push(t0 + 400.0, "milling_crushing", "Flour", 2, 4, 4);

        // Case A: Idle Demote Off + CategoryName -> pure category/item ascending
        LoggingTracker::FilterOptions f;
        f.window_sec = 600.0;
        f.sort_mode = LoggingTracker::SortMode::CategoryName;
        f.idle_demote_sec = 0.0;
        const auto s_cat_off = sort_store.BuildSnapshot(f);
        CHECK(s_cat_off.summary.size() == 5);
        CHECK(s_cat_off.summary[0].item_id == "Coal");
        CHECK(s_cat_off.summary[1].item_id == "CopperOre");
        CHECK(s_cat_off.summary[2].item_id == "Wood");
        CHECK(s_cat_off.summary[3].item_id == "Flour");
        CHECK(s_cat_off.summary[4].item_id == "CopperIngot");
        for (const auto& r : s_cat_off.summary)
        {
            CHECK(!r.is_idle);
        }

        // Case B: Idle Demote 5m (300s) + CategoryName -> active (Wood, Flour, CopperIngot) then idle (Coal, CopperOre)
        f.idle_demote_sec = 300.0;
        const auto s_cat_5m = sort_store.BuildSnapshot(f);
        CHECK(s_cat_5m.summary[0].item_id == "Wood" && !s_cat_5m.summary[0].is_idle);
        CHECK(s_cat_5m.summary[1].item_id == "Flour" && !s_cat_5m.summary[1].is_idle);
        CHECK(s_cat_5m.summary[2].item_id == "CopperIngot" && !s_cat_5m.summary[2].is_idle);
        CHECK(s_cat_5m.summary[3].item_id == "Coal" && s_cat_5m.summary[3].is_idle);
        CHECK(s_cat_5m.summary[4].item_id == "CopperOre" && s_cat_5m.summary[4].is_idle);
        CHECK(s_cat_5m.series.size() == 5);
        for (size_t i = 0; i < 5; ++i)
        {
            CHECK(s_cat_5m.series[i].item_id == s_cat_5m.summary[i].item_id);
        }

        // Case C: Idle Demote 3m (180s) + Rate1mDesc -> CopperIngot becomes idle (220s >= 180s); active: Wood > Flour
        f.sort_mode = LoggingTracker::SortMode::Rate1mDesc;
        f.idle_demote_sec = 180.0;
        const auto s_r1_3m = sort_store.BuildSnapshot(f);
        CHECK(s_r1_3m.summary[0].item_id == "Wood" && !s_r1_3m.summary[0].is_idle);
        CHECK(s_r1_3m.summary[1].item_id == "Flour" && !s_r1_3m.summary[1].is_idle);
        CHECK(s_r1_3m.summary[2].item_id == "CopperIngot" && s_r1_3m.summary[2].is_idle);
        CHECK(s_r1_3m.summary[3].item_id == "CopperOre" && s_r1_3m.summary[3].is_idle);
        CHECK(s_r1_3m.summary[4].item_id == "Coal" && s_r1_3m.summary[4].is_idle);

        // Case D: Idle Demote 5m (300s) + Rate5mDesc -> CopperIngot active with highest 5m rate (100 in 300s)
        f.sort_mode = LoggingTracker::SortMode::Rate5mDesc;
        f.idle_demote_sec = 300.0;
        const auto s_r5_5m = sort_store.BuildSnapshot(f);
        CHECK(s_r5_5m.summary[0].item_id == "CopperIngot" && !s_r5_5m.summary[0].is_idle);
        CHECK(s_r5_5m.summary[1].item_id == "Wood" && !s_r5_5m.summary[1].is_idle);
        CHECK(s_r5_5m.summary[2].item_id == "Flour" && !s_r5_5m.summary[2].is_idle);

        // Case E: Recovery — Coal produces 1 item at t0+401 -> immediately promoted back to active
        push(t0 + 401.0, "logging_mining", "Coal", 1, 1, 51);
        f.sort_mode = LoggingTracker::SortMode::CategoryName;
        f.idle_demote_sec = 300.0;
        const auto s_rec = sort_store.BuildSnapshot(f);
        CHECK(s_rec.summary[0].item_id == "Coal" && !s_rec.summary[0].is_idle);

        std::printf("[Test 16] Sort modes & idle demotion / recovery OK\n");
    }

    // Test 17: DashboardSettings defaults, persistence round-trip, clamping, and malformed INI resilience
    {
        LoggingTracker::DashboardSettings def;
        CHECK(def.dash_sort_idx == 1);   // 1m Rate
        CHECK(def.hud_sort_idx == 1);    // 1m Rate
        CHECK(def.idle_demote_idx == 1); // 3 min
        CHECK(def.hud_max_items == 10);

        const auto tmp_ini = std::filesystem::temp_directory_path() / "lt_test_dashboard_settings.ini";
        std::filesystem::remove(tmp_ini);

        // Missing file -> returns false and keeps defaults
        LoggingTracker::DashboardSettings missing;
        missing.dash_sort_idx = 0;
        CHECK(!missing.Load(tmp_ini));
        CHECK(missing == def);

        // Round-trip save & load
        LoggingTracker::DashboardSettings saved;
        saved.dash_sort_idx = 2;
        saved.hud_sort_idx = 0;
        saved.idle_demote_idx = 2;
        saved.hud_max_items = 15;
        CHECK(saved.Save(tmp_ini));

        LoggingTracker::DashboardSettings loaded;
        CHECK(loaded.Load(tmp_ini));
        CHECK(loaded == saved);

        // Malformed / out-of-range values -> clamped safely, invalid lines ignored
        {
            std::ofstream out(tmp_ini, std::ios::trunc);
            out << "# comment\n";
            out << "dash_sort_idx=99\n";
            out << "hud_sort_idx=-5\n";
            out << "idle_demote_idx=not_a_number\n";
            out << "hud_max_items=999\n";
            out << "unknown_key=123\n";
        }
        LoggingTracker::DashboardSettings clamped;
        CHECK(clamped.Load(tmp_ini));
        CHECK(clamped.dash_sort_idx == 2);
        CHECK(clamped.hud_sort_idx == 0);
        CHECK(clamped.idle_demote_idx == LoggingTracker::DashboardSettings::kDefaultIdleDemoteIdx);
        CHECK(clamped.hud_max_items == LoggingTracker::DashboardSettings::kMaxHudItemsLimit);

        std::filesystem::remove(tmp_ini);
        std::printf("[Test 17] DashboardSettings persistence & clamping OK\n");
    }

    // Test 18: HotkeyBinding parse/format, INI round-trip, fallback constants, and first_time_setup_done
    {
        using LoggingTracker::DashboardSettings;
        using LoggingTracker::FormatHotkey;
        using LoggingTracker::HotkeyBinding;
        using LoggingTracker::IsValidHotkeyVk;
        using LoggingTracker::ParseHotkey;

        CHECK(FormatHotkey(HotkeyBinding{}) == "F8");
        CHECK(FormatHotkey(HotkeyBinding{HotkeyBinding::kFallbackVk, HotkeyBinding::kFallbackMods}) == "Alt+Shift+I");

        HotkeyBinding parsed{};
        CHECK(ParseHotkey("F8", parsed) && parsed.vk == 0x77 && parsed.mods == 0);
        CHECK(ParseHotkey("alt+shift+i", parsed) &&
              parsed.vk == HotkeyBinding::kFallbackVk &&
              parsed.mods == HotkeyBinding::kFallbackMods);
        CHECK(ParseHotkey("Ctrl + Alt + F12", parsed) &&
              parsed.vk == 0x7B &&
              parsed.mods == (HotkeyBinding::kModCtrl | HotkeyBinding::kModAlt));
        CHECK(ParseHotkey("Insert", parsed) && parsed.vk == 0x2D && parsed.mods == 0);
        CHECK(ParseHotkey("Num0", parsed) && parsed.vk == 0x60 && parsed.mods == 0);
        CHECK(ParseHotkey("Tilde", parsed) && parsed.vk == 0xC0 && FormatHotkey(parsed) == "Grave");

        // Invalid / disallowed keys must be rejected
        CHECK(!IsValidHotkeyVk(0x1B)); // VK_ESCAPE
        CHECK(!IsValidHotkeyVk(0x01)); // VK_LBUTTON
        CHECK(!IsValidHotkeyVk(0x11)); // VK_CONTROL
        CHECK(!ParseHotkey("", parsed));
        CHECK(!ParseHotkey("Ctrl+Alt", parsed));
        CHECK(!ParseHotkey("Escape", parsed));
        CHECK(!ParseHotkey("NotAKey", parsed));

        // INI round-trip for toggle_hotkey + first_time_setup_done
        const auto tmp_hk_ini = std::filesystem::temp_directory_path() / "lt_test_hotkey_settings.ini";
        std::filesystem::remove(tmp_hk_ini);

        DashboardSettings s;
        CHECK(!s.first_time_setup_done);
        s.toggle_hotkey = HotkeyBinding{'P', HotkeyBinding::kModAlt};
        s.first_time_setup_done = true;
        CHECK(s.Save(tmp_hk_ini));

        DashboardSettings loaded;
        CHECK(loaded.Load(tmp_hk_ini));
        CHECK(loaded.toggle_hotkey == s.toggle_hotkey);
        CHECK(loaded.first_time_setup_done);

        // ResetDefaults resets hotkey to F8 without re-triggering first-time setup
        loaded.ResetDefaults();
        CHECK(loaded.toggle_hotkey == HotkeyBinding{});
        CHECK(loaded.first_time_setup_done);

        // Invalid toggle_hotkey in INI falls back to F8
        {
            std::ofstream out(tmp_hk_ini, std::ios::trunc);
            out << "toggle_hotkey=InvalidKey\n";
            out << "first_time_setup_done=1\n";
        }
        DashboardSettings bad_hk;
        CHECK(bad_hk.Load(tmp_hk_ini));
        CHECK(bad_hk.toggle_hotkey == HotkeyBinding{});
        CHECK(bad_hk.first_time_setup_done);

        std::filesystem::remove(tmp_hk_ini);
        std::printf("[Test 18] HotkeyBinding & first-time setup persistence OK\n");
    }

    // Test 19: Official item display names (English default & Korean) and item_lang persistence
    {
        using LoggingTracker::DashboardSettings;
        using LoggingTracker::GetItemDisplayName;

        // English official names (default)
        CHECK(GetItemDisplayName("CopperOre", DashboardSettings::kLangEnglish) == "Ore");
        CHECK(GetItemDisplayName("CopperIngot", DashboardSettings::kLangEnglish) == "Ingot");
        CHECK(GetItemDisplayName("IronIngot", DashboardSettings::kLangEnglish) == "Refined Ingot");
        CHECK(GetItemDisplayName("StealIngot", DashboardSettings::kLangEnglish) == "Pal Metal Ingot");
        CHECK(GetItemDisplayName("StainlessSteel", DashboardSettings::kLangEnglish) == "Hexolite");
        CHECK(GetItemDisplayName("RainbowCrystal", DashboardSettings::kLangEnglish) == "Hexolite Quartz");
        CHECK(GetItemDisplayName("Quartz", DashboardSettings::kLangEnglish) == "Pure Quartz");
        CHECK(GetItemDisplayName("Wood_Fine", DashboardSettings::kLangEnglish) == "Hardwood");
        CHECK(GetItemDisplayName("SkyIslandOre", DashboardSettings::kLangEnglish) == "Soralite");
        CHECK(GetItemDisplayName("SkyislandIngot", DashboardSettings::kLangEnglish) == "Soralite Ingot");
        CHECK(GetItemDisplayName("ManganeseOre", DashboardSettings::kLangEnglish) == "Coralum Ore");
        CHECK(GetItemDisplayName("ManganeseIngot", DashboardSettings::kLangEnglish) == "Coralum Ingot");
        CHECK(GetItemDisplayName("Plastic", DashboardSettings::kLangEnglish) == "Plasteel");
        CHECK(GetItemDisplayName("Chromium", DashboardSettings::kLangEnglish) == "Chromite");
        CHECK(GetItemDisplayName("CrudeOil", DashboardSettings::kLangEnglish) == "Crude Oil");
        CHECK(GetItemDisplayName("Pal_crystal_S", DashboardSettings::kLangEnglish) == "Paldium Fragment");
        CHECK(GetItemDisplayName("PalUpgradeStone", DashboardSettings::kLangEnglish) == "Small Pal Soul");
        CHECK(GetItemDisplayName("PalUpgradeStone2", DashboardSettings::kLangEnglish) == "Medium Pal Soul");
        CHECK(GetItemDisplayName("PalUpgradeStone3", DashboardSettings::kLangEnglish) == "Large Pal Soul");

        // Korean official names
        CHECK(GetItemDisplayName("Wood", DashboardSettings::kLangKorean) == "목재");
        CHECK(GetItemDisplayName("Wood_Fine", DashboardSettings::kLangKorean) == "단단한 목재");
        CHECK(GetItemDisplayName("CopperOre", DashboardSettings::kLangKorean) == "금속 광석");
        CHECK(GetItemDisplayName("StealIngot", DashboardSettings::kLangKorean) == "팰 금속 주괴");
        CHECK(GetItemDisplayName("StainlessSteel", DashboardSettings::kLangKorean) == "헥소라이트");
        CHECK(GetItemDisplayName("RainbowCrystal", DashboardSettings::kLangKorean) == "헥소 석영");
        CHECK(GetItemDisplayName("SkyIslandOre", DashboardSettings::kLangKorean) == "솔라이트");
        CHECK(GetItemDisplayName("SkyislandIngot", DashboardSettings::kLangKorean) == "솔라이트 주괴");
        CHECK(GetItemDisplayName("ManganeseOre", DashboardSettings::kLangKorean) == "코랄리움 광석");
        CHECK(GetItemDisplayName("ManganeseIngot", DashboardSettings::kLangKorean) == "코랄리움 주괴");
        CHECK(GetItemDisplayName("Pal_crystal_S", DashboardSettings::kLangKorean) == "팰지움 파편");
        CHECK(GetItemDisplayName("CrudeOil", DashboardSettings::kLangKorean) == "원유");

        // Unknown item falls back to raw item_id
        CHECK(GetItemDisplayName("FutureUnknownOre", DashboardSettings::kLangEnglish) == "FutureUnknownOre");
        CHECK(GetItemDisplayName("FutureUnknownOre", DashboardSettings::kLangKorean) == "FutureUnknownOre");

        // INI persistence & ResetDefaults for item_lang
        const auto tmp_lang_ini = std::filesystem::temp_directory_path() / "lt_test_lang_settings.ini";
        std::filesystem::remove(tmp_lang_ini);

        DashboardSettings s;
        CHECK(s.item_lang_idx == DashboardSettings::kLangEnglish);
        s.item_lang_idx = DashboardSettings::kLangKorean;
        CHECK(s.Save(tmp_lang_ini));

        DashboardSettings loaded;
        CHECK(loaded.Load(tmp_lang_ini));
        CHECK(loaded.item_lang_idx == DashboardSettings::kLangKorean);

        loaded.ResetDefaults();
        CHECK(loaded.item_lang_idx == DashboardSettings::kLangEnglish);

        loaded.item_lang_idx = 99;
        loaded.Clamp();
        CHECK(loaded.item_lang_idx == DashboardSettings::kLangKorean);

        std::filesystem::remove(tmp_lang_ini);
        std::printf("[Test 19] Official item display names & language setting OK\n");
    }

    // Test 20: Power tracking opt-in filter (include_power), show_power INI persistence, and PowerGen/PowerUse labels
    {
        using LoggingTracker::DashboardSettings;
        using LoggingTracker::FilterOptions;
        using LoggingTracker::GetItemDisplayName;
        using LoggingTracker::MetricRow;
        using LoggingTracker::MetricStore;

        CHECK(GetItemDisplayName("PowerGen", DashboardSettings::kLangEnglish) == "Power Gen");
        CHECK(GetItemDisplayName("PowerUse", DashboardSettings::kLangEnglish) == "Power Use");
        CHECK(GetItemDisplayName("PowerGen", DashboardSettings::kLangKorean) == "전력 생산");
        CHECK(GetItemDisplayName("PowerUse", DashboardSettings::kLangKorean) == "전력 소비");

        MetricStore pstore(3600);
        MetricRow wood;
        wood.epoch_sec = 1700009000.0;
        wood.base_camp_id = "base_p";
        wood.facility_category = "logging_mining";
        wood.map_object_id = "LoggingSite";
        wood.item_id = "Wood";
        wood.current_stock = 100;
        wood.produced_delta = 5;
        wood.produced_total = 5;
        wood.rate_per_sec = 5.0;
        pstore.PushRow(wood);

        MetricRow pgen;
        pgen.epoch_sec = 1700009000.0;
        pgen.base_camp_id = "base_p";
        pgen.facility_category = "power";
        pgen.map_object_id = "PowerGrid";
        pgen.item_id = "PowerGen";
        pgen.current_stock = 820000;
        pgen.produced_delta = 54000;
        pgen.produced_total = 54000;
        pgen.rate_per_sec = 54000.0;
        pstore.PushRow(pgen);

        MetricRow puse;
        puse.epoch_sec = 1700009000.0;
        puse.base_camp_id = "base_p";
        puse.facility_category = "power";
        puse.map_object_id = "PowerGrid";
        puse.item_id = "PowerUse";
        puse.current_stock = 3800;
        puse.produced_delta = 3800;
        puse.produced_total = 3800;
        puse.rate_per_sec = 3800.0;
        pstore.PushRow(puse);

        // Idle regular item (never produced) + power-only base
        MetricRow idle_coal;
        idle_coal.epoch_sec = 1700009000.0;
        idle_coal.base_camp_id = "base_p";
        idle_coal.facility_category = "logging_mining";
        idle_coal.map_object_id = "CoalMiningSite";
        idle_coal.item_id = "Coal";
        idle_coal.current_stock = 10;
        idle_coal.produced_delta = 0;
        idle_coal.produced_total = 0;
        idle_coal.rate_per_sec = 0.0;
        pstore.PushRow(idle_coal);

        MetricRow ponly_base = pgen;
        ponly_base.base_camp_id = "base_power_only";
        pstore.PushRow(ponly_base);

        // Default (include_power == false): power category, power-only base, and power series hidden
        FilterOptions f_off;
        CHECK(!f_off.include_power);
        const auto s_off = pstore.BuildSnapshot(f_off);
        CHECK(s_off.base_camp_ids.size() == 1 && s_off.base_camp_ids[0] == "base_p");
        CHECK(s_off.categories.size() == 1 && s_off.categories[0] == "logging_mining");
        CHECK(s_off.summary.size() == 2); // Wood + Coal

        // Opt-in (include_power == true) with Rate1mDesc + idle demotion:
        // Active regular (Wood) -> Active power (PowerGen, PowerUse) -> Idle regular (Coal)
        FilterOptions f_on;
        f_on.include_power = true;
        f_on.sort_mode = LoggingTracker::SortMode::Rate1mDesc;
        f_on.idle_demote_sec = 180.0;
        const auto s_on = pstore.BuildSnapshot(f_on);
        CHECK(s_on.base_camp_ids.size() == 2);
        CHECK(s_on.categories.size() == 2);
        CHECK(s_on.summary.size() == 4);
        CHECK(s_on.summary[0].item_id == "Wood" && !s_on.summary[0].is_idle);
        CHECK(s_on.summary[1].item_id == "PowerGen" && !s_on.summary[1].is_idle);
        CHECK(s_on.summary[2].item_id == "PowerUse" && !s_on.summary[2].is_idle);
        CHECK(s_on.summary[3].item_id == "Coal" && s_on.summary[3].is_idle);

        // ExportCsv respects include_power flag
        const auto tmp_pwr_csv = std::filesystem::temp_directory_path() / "lt_test_power_export.csv";
        std::filesystem::remove(tmp_pwr_csv);
        CHECK(pstore.ExportCsv(tmp_pwr_csv, false) == 2); // Only Wood + Coal
        CHECK(pstore.ExportCsv(tmp_pwr_csv, true) == 5);  // Wood + Coal + 3 power rows
        std::filesystem::remove(tmp_pwr_csv);

        // Facility == "power" isolates only PowerGen and PowerUse
        FilterOptions f_only;
        f_only.include_power = true;
        f_only.category = "power";
        const auto s_only = pstore.BuildSnapshot(f_only);
        CHECK(s_only.summary.size() == 2);
        CHECK(s_only.series.size() == 2);

        // INI persistence for show_power (default false)
        const auto tmp_pwr_ini = std::filesystem::temp_directory_path() / "lt_test_power_settings.ini";
        std::filesystem::remove(tmp_pwr_ini);

        DashboardSettings ds;
        CHECK(!ds.show_power);
        ds.show_power = true;
        CHECK(ds.Save(tmp_pwr_ini));

        DashboardSettings ds_loaded;
        CHECK(ds_loaded.Load(tmp_pwr_ini));
        CHECK(ds_loaded.show_power);

        ds_loaded.ResetDefaults();
        CHECK(!ds_loaded.show_power);

        std::filesystem::remove(tmp_pwr_ini);
        std::printf("[Test 20] Power opt-in filter & settings persistence OK\n");
    }

    return 0;
}
