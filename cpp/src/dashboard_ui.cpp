#include "dashboard_ui.hpp"
#include "icon_cache.hpp"
#include "mod_meta.hpp"

#include <Windows.h>

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace LoggingTracker
{
    namespace
    {
        constexpr const char* kWindowLabels[] = {"1 min", "5 min", "15 min", "1 hour"};
        constexpr double kWindowSeconds[] = {60.0, 300.0, 900.0, 3600.0};
        constexpr const char* kModeLabels[] = {"Rate (items/min)", "Cumulative Total", "Current Stock"};
        constexpr const char* kDashSortLabels[] = {"Category / Name", "1m Rate", "5m Rate"};
        constexpr const char* kHudSortLabels[] = {"Sync Dashboard", "1m Rate", "5m Rate"};
        constexpr const char* kIdleDemoteLabels[] = {"Off", "3 min", "5 min"};
        constexpr double kIdleDemoteSeconds[] = {0.0, 180.0, 300.0};
        constexpr const char* kItemLangLabels[] = {"English", "한국어"};

        std::string FormatPlotLabel(const PlotSeries& s, int item_lang_idx)
        {
            const std::string name = GetItemDisplayName(s.item_id, item_lang_idx);
            if (s.label.rfind(s.item_id, 0) == 0)
            {
                return name + s.label.substr(s.item_id.size());
            }
            return name + " (" + s.category + ")";
        }

        ImVec4 GetItemColor(const std::string& item_id)
        {
            if (item_id == "Wood") return ImVec4(0.46f, 0.82f, 0.44f, 1.0f);
            if (item_id == "Wood_Fine") return ImVec4(0.32f, 0.74f, 0.56f, 1.0f);
            if (item_id == "Stone") return ImVec4(0.70f, 0.78f, 0.88f, 1.0f);
            if (item_id == "CopperOre") return ImVec4(0.94f, 0.56f, 0.28f, 1.0f);
            if (item_id == "Coal") return ImVec4(0.54f, 0.60f, 0.72f, 1.0f);
            if (item_id == "Sulfur") return ImVec4(0.95f, 0.84f, 0.30f, 1.0f);
            if (item_id == "Quartz") return ImVec4(0.48f, 0.86f, 0.96f, 1.0f);
            if (item_id == "RainbowCrystal") return ImVec4(0.78f, 0.52f, 0.96f, 1.0f);
            if (item_id == "SkyIslandOre") return ImVec4(0.52f, 0.76f, 0.98f, 1.0f);
            if (item_id == "ManganeseOre") return ImVec4(0.84f, 0.48f, 0.68f, 1.0f);
            if (item_id == "Chromium") return ImVec4(0.62f, 0.72f, 0.86f, 1.0f);
            if (item_id == "CrudeOil") return ImVec4(0.38f, 0.44f, 0.52f, 1.0f);
            if (item_id == "CopperIngot") return ImVec4(0.92f, 0.66f, 0.34f, 1.0f);
            if (item_id == "IronIngot") return ImVec4(0.76f, 0.82f, 0.90f, 1.0f);
            if (item_id == "StealIngot") return ImVec4(0.60f, 0.78f, 0.94f, 1.0f);
            if (item_id == "Plastic") return ImVec4(0.58f, 0.88f, 0.78f, 1.0f);
            if (item_id == "SkyislandIngot") return ImVec4(0.46f, 0.72f, 0.98f, 1.0f);
            if (item_id == "StainlessSteel") return ImVec4(0.84f, 0.58f, 0.96f, 1.0f);
            if (item_id == "ManganeseIngot") return ImVec4(0.92f, 0.52f, 0.66f, 1.0f);
            if (item_id == "Charcoal") return ImVec4(0.48f, 0.52f, 0.58f, 1.0f);
            if (item_id == "Pal_crystal_S") return ImVec4(0.34f, 0.82f, 0.98f, 1.0f);
            if (item_id == "Flour") return ImVec4(0.96f, 0.92f, 0.78f, 1.0f);
            if (item_id == "Fiber") return ImVec4(0.72f, 0.84f, 0.46f, 1.0f);
            if (item_id == "PalUpgradeStone" || item_id == "PalUpgradeStone2" ||
                item_id == "PalUpgradeStone3" || item_id == "PalUpgradeStone4")
            {
                return ImVec4(0.56f, 0.64f, 0.96f, 1.0f);
            }
            if (item_id == "PowerGen") return ImVec4(0.98f, 0.86f, 0.24f, 1.0f);
            if (item_id == "PowerUse") return ImVec4(0.96f, 0.44f, 0.34f, 1.0f);
            return ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
        }
        const char* FormatShortCategory(const std::string& category)
        {
            if (category == "logging_mining") return "Log/Mine";
            if (category == "smelting") return "Smelt";
            if (category == "milling_crushing") return "Mill/Crush";
            if (category == "converting") return "Convert";
            if (category == "power") return "Power";
            return category.c_str();
        }
        std::string FormatCompactDouble(double val)
        {
            char buf[32]{};
            const double av = (val < 0.0) ? -val : val;
            if (av >= 1000000.0)
            {
                std::snprintf(buf, sizeof(buf), "%.1fM", val / 1000000.0);
            }
            else if (av >= 1000.0)
            {
                std::snprintf(buf, sizeof(buf), "%.1fK", val / 1000.0);
            }
            else
            {
                std::snprintf(buf, sizeof(buf), "%.1f", val);
            }
            return buf;
        }
        std::string FormatCompactInt(int64_t val)
        {
            char buf[32]{};
            const int64_t av = (val < 0) ? -val : val;
            if (av >= 1000000)
            {
                std::snprintf(buf, sizeof(buf), "%.1fM", static_cast<double>(val) / 1000000.0);
            }
            else if (av >= 1000)
            {
                std::snprintf(buf, sizeof(buf), "%.1fK", static_cast<double>(val) / 1000.0);
            }
            else
            {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(val));
            }
            return buf;
        }
    } // namespace

    DashboardUI::DashboardUI(std::filesystem::path logs_dir, BaseAliasStore& aliases)
        : m_logs_dir(std::move(logs_dir)),
          m_settings_path(m_logs_dir / "dashboard_settings.ini"),
          m_aliases(aliases)
    {
        if (!m_settings.Load(m_settings_path))
        {
            m_settings.Save(m_settings_path);
        }
    }

    void DashboardUI::CompleteFirstTimeSetup()
    {
        m_capturing_hotkey = false;
        m_capture_wait_release = false;
        if (!m_settings.first_time_setup_done)
        {
            m_settings.first_time_setup_done = true;
            m_settings.Save(m_settings_path);
        }
    }

    bool DashboardUI::ConsumeHotkeyJustCaptured()
    {
        const bool was = m_hotkey_just_captured;
        m_hotkey_just_captured = false;
        return was;
    }

    DashboardUI::~DashboardUI()
    {
        DestroyImPlotContext();
    }

    void DashboardUI::DestroyImPlotContext()
    {
        if (m_implot_ctx)
        {
            ImPlot::DestroyContext(m_implot_ctx);
            m_implot_ctx = nullptr;
        }
    }

    void DashboardUI::ApplyOverlayTheme(float ui_scale)
    {
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        ImGuiStyle& s = ImGui::GetStyle();
        s = ImGuiStyle();
        ImGui::StyleColorsDark(&s);
        s.WindowRounding = 8.0f;
        s.ChildRounding = 6.0f;
        s.FrameRounding = 4.0f;
        s.PopupRounding = 6.0f;
        s.WindowPadding = ImVec2(12.0f, 10.0f);
        s.FramePadding = ImVec2(8.0f, 4.0f);
        s.ItemSpacing = ImVec2(8.0f, 6.0f);
        s.WindowBorderSize = 1.0f;

        auto& c = s.Colors;
        c[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.09f, 0.12f, 0.88f);
        c[ImGuiCol_ChildBg] = ImVec4(0.11f, 0.13f, 0.17f, 0.90f);
        c[ImGuiCol_Border] = ImVec4(0.28f, 0.33f, 0.42f, 0.55f);
        c[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.12f, 0.16f, 0.95f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.14f, 0.20f, 0.28f, 0.96f);
        c[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.18f, 0.24f, 0.90f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.27f, 0.36f, 0.95f);
        c[ImGuiCol_Button] = ImVec4(0.20f, 0.32f, 0.48f, 0.85f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.26f, 0.42f, 0.62f, 0.95f);
        c[ImGuiCol_Header] = ImVec4(0.18f, 0.26f, 0.38f, 0.80f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.35f, 0.50f, 0.90f);
        c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

        s.ScaleAllSizes(scale);
        s.FontScaleDpi = scale;
    }

    void DashboardUI::EnsureImPlotContext()
    {
        if (!m_implot_ctx)
        {
            m_implot_ctx = ImPlot::CreateContext();
        }
        ImPlot::SetCurrentContext(m_implot_ctx);
    }

    void DashboardUI::RefreshCacheIfNeeded(const MetricStore& store)
    {
        m_filter.window_sec = kWindowSeconds[std::clamp(m_window_idx, 0, 3)];
        m_filter.mode = static_cast<MetricMode>(std::clamp(m_mode_idx, 0, 2));
        m_filter.sort_mode = static_cast<SortMode>(std::clamp(m_settings.dash_sort_idx, 0, 2));
        m_filter.idle_demote_sec = kIdleDemoteSeconds[std::clamp(m_settings.idle_demote_idx, 0, 2)];
        m_filter.include_power = m_settings.show_power;

        const uint64_t rev = store.GetRevision();
        if (!m_has_cache || rev != m_cached_revision || !(m_filter == m_cached_filter))
        {
            m_cached_snap = store.BuildSnapshot(m_filter);

            // Auto-reset stale Base/Facility filters (e.g. after switching to another save file)
            bool filter_reset = false;
            if (!m_filter.base_camp_id.empty())
            {
                const bool base_exists = std::find(
                    m_cached_snap.base_camp_ids.begin(),
                    m_cached_snap.base_camp_ids.end(),
                    m_filter.base_camp_id) != m_cached_snap.base_camp_ids.end();
                if (!base_exists)
                {
                    m_filter.base_camp_id.clear();
                    m_filter.aggregate_bases = true;
                    filter_reset = true;
                }
            }
            if (!m_filter.category.empty())
            {
                const bool cat_exists = std::find(
                    m_cached_snap.categories.begin(),
                    m_cached_snap.categories.end(),
                    m_filter.category) != m_cached_snap.categories.end();
                if (!cat_exists)
                {
                    m_filter.category.clear();
                    filter_reset = true;
                }
            }
            if (filter_reset)
            {
                m_selected_item_id.clear();
                m_cached_snap = store.BuildSnapshot(m_filter);
            }

            m_cached_revision = m_cached_snap.revision;
            m_cached_filter = m_filter;
            m_has_cache = true;
            ++m_snapshot_rebuilds;

            if (m_cached_snap.base_camp_ids.size() > 1 && m_filter.base_camp_id.empty() && !m_filter.aggregate_bases)
            {
                for (auto& s : m_cached_snap.series)
                {
                    s.label = s.item_id + " [" + s.category + " @ " + m_aliases.GetDisplayName(s.base_camp_id) + "]";
                }
            }
        }
    }

    void DashboardUI::RenderKpiCards(IconCache* icons, float ui_scale)
    {
        if (m_cached_snap.summary.empty())
        {
            return;
        }

        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        const float card_w = 235.0f * scale;
        const float card_h = 62.0f * scale;
        const float avail_w = ImGui::GetContentRegionAvail().x;
        const int max_per_row = std::max(1, static_cast<int>(avail_w / (card_w + 8.0f * scale)));
        const bool has_selection = !m_selected_item_id.empty();

        for (size_t i = 0; i < m_cached_snap.summary.size(); ++i)
        {
            const auto& r = m_cached_snap.summary[i];
            if (i > 0 && (static_cast<int>(i) % max_per_row) != 0)
            {
                ImGui::SameLine();
            }

            const bool is_selected = has_selection && (r.item_id == m_selected_item_id);
            const ImVec4 col = GetItemColor(r.item_id);
            const ImTextureID tex = icons ? icons->Get(r.item_id) : static_cast<ImTextureID>(0);

            ImGui::PushID(static_cast<int>(i));
            const bool dim_unselected = has_selection && !is_selected;
            const bool dim_idle = !dim_unselected && !is_selected && r.is_idle;
            const bool pushed_alpha = dim_unselected || dim_idle;
            if (dim_unselected)
            {
                ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.45f);
            }
            else if (dim_idle)
            {
                ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.60f);
            }
            if (is_selected)
            {
                ImGui::PushStyleColor(ImGuiCol_Border, col);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.18f, 0.24f, 0.34f, 0.96f));
            }
            ImGui::BeginChild(
                "##KpiCard",
                ImVec2(card_w, card_h),
                ImGuiChildFlags_Borders,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
            if (hovered)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                {
                    m_selected_item_id = is_selected ? std::string{} : r.item_id;
                }
            }
            if (tex != static_cast<ImTextureID>(0))
            {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f * scale);
                ImGui::Image(tex, ImVec2(28.0f * scale, 28.0f * scale));
                ImGui::SameLine();
            }
            ImGui::BeginGroup();
            const std::string item_name = GetItemDisplayName(r.item_id, m_settings.item_lang_idx);
            ImGui::TextColored(col, "%s", item_name.c_str());
            ImGui::SameLine();
            const bool show_base_tag =
                m_cached_snap.base_camp_ids.size() > 1 &&
                m_filter.base_camp_id.empty() &&
                !m_filter.aggregate_bases &&
                !r.base_camp_id.empty();
            const char* idle_tag = r.is_idle ? " [Idle]" : "";
            if (show_base_tag)
            {
                const std::string bname = m_aliases.GetDisplayName(r.base_camp_id);
                ImGui::TextDisabled("(%s @ %s)%s", FormatShortCategory(r.category), bname.c_str(), idle_tag);
            }
            else
            {
                ImGui::TextDisabled("(%s)%s", FormatShortCategory(r.category), idle_tag);
            }
            if (r.category == "power")
            {
                const std::string rate_str = FormatCompactDouble(r.rate_per_min_1m);
                const std::string stk_str = FormatCompactInt(r.current_stock);
                const std::string tot_str = FormatCompactInt(r.produced_total);
                ImGui::Text("%s /min", rate_str.c_str());
                ImGui::SameLine();
                if (r.item_id == "PowerUse")
                {
                    ImGui::TextDisabled("Load %s/s | Tot %s", stk_str.c_str(), tot_str.c_str());
                }
                else
                {
                    ImGui::TextDisabled("Stk %s | Tot %s", stk_str.c_str(), tot_str.c_str());
                }
            }
            else
            {
                ImGui::Text("%.1f /min", r.rate_per_min_1m);
                ImGui::SameLine();
                ImGui::TextDisabled("Stk %lld | Tot %lld",
                                    static_cast<long long>(r.current_stock),
                                    static_cast<long long>(r.produced_total));
            }
            ImGui::EndGroup();
            ImGui::EndChild();
            if (is_selected)
            {
                ImGui::PopStyleColor(2);
            }
            if (pushed_alpha)
            {
                ImGui::PopStyleVar();
            }
            if (hovered)
            {
                ImGui::SetTooltip("%s", is_selected ? "Click to show all resources" : "Click to focus on this resource");
            }
            ImGui::PopID();
        }
    }

    void DashboardUI::RenderMiniHud(const MetricStore& store, bool bridge_active, IconCache* icons, float ui_scale)
    {
        if (!ImGui::GetCurrentContext())
        {
            return;
        }
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        RefreshCacheIfNeeded(store);

        ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f), "Production HUD");
        ImGui::SameLine();
        const std::string scope_label = m_filter.base_camp_id.empty()
            ? (m_filter.aggregate_bases ? "Total" : "Per Base")
            : m_aliases.GetDisplayName(m_filter.base_camp_id);
        ImGui::TextDisabled("[%s | %s]", scope_label.c_str(), bridge_active ? "Live" : "Waiting");
        ImGui::Separator();

        if (m_cached_snap.summary.empty())
        {
            ImGui::TextDisabled("Waiting for production...");
        }
        else
        {
            const auto& summary = m_cached_snap.summary;
            std::vector<size_t> order(summary.size());
            for (size_t i = 0; i < summary.size(); ++i)
            {
                order[i] = i;
            }
            if (m_settings.hud_sort_idx == 1 || m_settings.hud_sort_idx == 2)
            {
                const SortMode hud_mode = (m_settings.hud_sort_idx == 1) ? SortMode::Rate1mDesc : SortMode::Rate5mDesc;
                const bool demote_idle = m_filter.idle_demote_sec > 0.0;
                std::stable_sort(order.begin(), order.end(), [&](size_t ia, size_t ib) {
                    return MetricStore::CompareSummaryRows(summary[ia], summary[ib], hud_mode, demote_idle);
                });
            }

            const size_t max_visible = m_settings.hud_max_items > 0
                ? static_cast<size_t>(m_settings.hud_max_items)
                : summary.size();

            std::vector<size_t> regular_indices;
            std::vector<size_t> power_indices;
            for (size_t idx : order)
            {
                const auto& r = summary[idx];
                if (!m_selected_item_id.empty() && r.item_id != m_selected_item_id)
                {
                    continue;
                }
                if (r.category == "power")
                {
                    power_indices.push_back(idx);
                }
                else
                {
                    regular_indices.push_back(idx);
                }
            }

            const size_t total_matching = regular_indices.size() + power_indices.size();
            std::vector<size_t> visible_indices;
            visible_indices.reserve(std::min(total_matching, max_visible));

            if (m_selected_item_id.empty() && !power_indices.empty() && max_visible > 0)
            {
                // Reserve up to the last 2 slots (e.g. slots 9 and 10 out of 10) for power gen/use
                const size_t power_reserve = std::min<size_t>(power_indices.size(), std::min<size_t>(2, max_visible));
                const size_t regular_cap = max_visible - power_reserve;
                const size_t reg_take = std::min(regular_indices.size(), regular_cap);
                const size_t remaining = max_visible - reg_take;
                const size_t power_take = std::min(power_indices.size(), remaining);
                for (size_t i = 0; i < reg_take; ++i)
                {
                    visible_indices.push_back(regular_indices[i]);
                }
                for (size_t i = 0; i < power_take; ++i)
                {
                    visible_indices.push_back(power_indices[i]);
                }
            }
            else
            {
                for (size_t idx : regular_indices)
                {
                    if (visible_indices.size() >= max_visible) break;
                    visible_indices.push_back(idx);
                }
                for (size_t idx : power_indices)
                {
                    if (visible_indices.size() >= max_visible) break;
                    visible_indices.push_back(idx);
                }
            }

            const size_t shown = visible_indices.size();
            for (size_t idx : visible_indices)
            {
                const auto& r = summary[idx];
                const bool dim_idle = r.is_idle;
                if (dim_idle)
                {
                    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.55f);
                }
                const ImVec4 col = GetItemColor(r.item_id);
                const ImTextureID tex = icons ? icons->Get(r.item_id) : static_cast<ImTextureID>(0);
                if (tex != static_cast<ImTextureID>(0))
                {
                    ImGui::Image(tex, ImVec2(16.0f * scale, 16.0f * scale));
                    ImGui::SameLine();
                }
                const std::string item_name = GetItemDisplayName(r.item_id, m_settings.item_lang_idx);
                ImGui::TextColored(col, "%s", item_name.c_str());
                ImGui::SameLine(0.0f, 8.0f * scale);
                if (r.category == "power")
                {
                    const std::string rate_str = FormatCompactDouble(r.rate_per_min_1m);
                    const std::string stk_str = FormatCompactInt(r.current_stock);
                    ImGui::Text("%s/m", rate_str.c_str());
                    ImGui::SameLine();
                    if (r.item_id == "PowerUse")
                    {
                        ImGui::TextDisabled("(%s/s)", stk_str.c_str());
                    }
                    else
                    {
                        ImGui::TextDisabled("(Stk %s)", stk_str.c_str());
                    }
                }
                else
                {
                    ImGui::Text("%5.1f/m", r.rate_per_min_1m);
                    ImGui::SameLine();
                    ImGui::TextDisabled("(Stk %lld)", static_cast<long long>(r.current_stock));
                }
                if (dim_idle)
                {
                    ImGui::PopStyleVar();
                }
            }
            if (total_matching > shown)
            {
                ImGui::TextDisabled("... +%zu more", total_matching - shown);
            }
        }

        ImGui::Separator();
        const std::string hk_label = GetToggleHotkeyLabel();
        ImGui::TextDisabled("[%s] Full Dashboard", hk_label.c_str());
    }

    bool DashboardUI::RenderHotkeyCaptureControl(const char* id, float ui_scale, bool& esc_consumed)
    {
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        bool changed = false;

        const std::string current_label = GetToggleHotkeyLabel();
        std::string btn_label;
        if (m_capturing_hotkey)
        {
            btn_label = std::string("Press a key... (Esc to cancel)") + id;
        }
        else
        {
            btn_label = current_label + id;
        }

        if (m_capturing_hotkey)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.42f, 0.14f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.72f, 0.50f, 0.18f, 0.98f));
        }
        if (ImGui::Button(btn_label.c_str(), ImVec2(220.0f * scale, 0.0f)))
        {
            m_capturing_hotkey = !m_capturing_hotkey;
            m_capture_wait_release = m_capturing_hotkey;
        }
        if (m_capturing_hotkey)
        {
            ImGui::PopStyleColor(2);
        }

        if (!m_capturing_hotkey)
        {
            return false;
        }

        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0)
        {
            m_capturing_hotkey = false;
            m_capture_wait_release = false;
            esc_consumed = true;
            return false;
        }

        if (m_capture_wait_release)
        {
            bool any_valid_down = false;
            for (int vk = 0x08; vk <= 0xDE; ++vk)
            {
                if (IsValidHotkeyVk(vk) && ((GetAsyncKeyState(vk) & 0x8000) != 0))
                {
                    any_valid_down = true;
                    break;
                }
            }
            if (!any_valid_down)
            {
                m_capture_wait_release = false;
            }
            return false;
        }

        for (int vk = 0x08; vk <= 0xDE; ++vk)
        {
            if (!IsValidHotkeyVk(vk))
            {
                continue;
            }
            if ((GetAsyncKeyState(vk) & 0x8000) != 0)
            {
                int mods = 0;
                if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) mods |= HotkeyBinding::kModCtrl;
                if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) mods |= HotkeyBinding::kModAlt;
                if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) mods |= HotkeyBinding::kModShift;

                m_settings.toggle_hotkey = HotkeyBinding{vk, mods};
                m_settings.Clamp();
                m_capturing_hotkey = false;
                m_hotkey_just_captured = true;
                changed = true;
                break;
            }
        }
        return changed;
    }

    bool DashboardUI::RenderFirstTimeSetup(float ui_scale)
    {
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        if (vp)
        {
            ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        }
        ImGui::SetNextWindowSize(ImVec2(480.0f * scale, 0.0f), ImGuiCond_Always);

        bool open = true;
        const std::string title = std::string(Meta::kModName) + " - First-Time Setup###LoggingTrackerFirstTimeSetup";
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
        bool esc_consumed = false;
        bool finish_clicked = false;

        if (ImGui::Begin(title.c_str(), &open, flags))
        {
            ImGui::TextWrapped(
                "Choose your preferred hotkey to cycle between Hidden, Production HUD, and Full Dashboard. "
                "The default hotkey is F8.");
            ImGui::Spacing();
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled(
                "Tip: Even if your keyboard has no F8 key or you close this window, "
                "you can always toggle the overlay with Alt+Shift+I or edit logs/dashboard_settings.ini.");
            ImGui::PopTextWrapPos();

            ImGui::Spacing();
            ImGui::SeparatorText("Toggle Hotkey");
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Hotkey:");
            ImGui::SameLine();
            if (RenderHotkeyCaptureControl("##FirstTimeHotkey", scale, esc_consumed))
            {
                m_settings.Save(m_settings_path);
            }
            ImGui::SameLine();
            if (ImGui::Button("Reset F8##FirstTimeReset"))
            {
                m_capturing_hotkey = false;
                m_settings.toggle_hotkey = HotkeyBinding{};
                m_settings.Save(m_settings_path);
            }
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("Supports single keys (e.g. F8, Insert, O) or Ctrl/Alt/Shift combos.");
            ImGui::PopTextWrapPos();

            ImGui::Spacing();
            ImGui::Separator();
            if (ImGui::Button("Finish Setup", ImVec2(140.0f * scale, 0.0f)))
            {
                finish_clicked = true;
            }
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("or press Esc / %s", GetToggleHotkeyLabel().c_str());
        }
        ImGui::End();

        const bool esc_close = !m_capturing_hotkey && !esc_consumed && ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (!open || finish_clicked || esc_close)
        {
            CompleteFirstTimeSetup();
            return false;
        }
        return true;
    }

    void DashboardUI::RenderSettingsModal(const MetricStore& store, float ui_scale)
    {
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        if (vp)
        {
            ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        }
        ImGui::SetNextWindowSize(ImVec2(420.0f * scale, 0.0f), ImGuiCond_Appearing);

        bool open = true;
        if (!ImGui::BeginPopupModal("Dashboard Settings", &open, ImGuiWindowFlags_AlwaysAutoResize))
        {
            m_capturing_hotkey = false;
            return;
        }

        bool changed = false;
        bool esc_consumed = false;

        ImGui::SeparatorText("Hotkey");
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Toggle Overlay:");
        ImGui::SameLine();
        if (RenderHotkeyCaptureControl("##SettingsHotkey", scale, esc_consumed))
        {
            changed = true;
        }
        ImGui::TextDisabled("Fallback shortcut: Alt+Shift+I (always active)");

        ImGui::Spacing();
        ImGui::SeparatorText("Language");
        ImGui::SetNextItemWidth(190.0f * scale);
        if (ImGui::Combo("Item Names##ItemLang", &m_settings.item_lang_idx, kItemLangLabels, IM_ARRAYSIZE(kItemLangLabels)))
        {
            changed = true;
        }

        ImGui::Spacing();
        ImGui::SeparatorText("Dashboard");
        ImGui::SetNextItemWidth(190.0f * scale);
        if (ImGui::Combo("Sort Order##DashSort", &m_settings.dash_sort_idx, kDashSortLabels, IM_ARRAYSIZE(kDashSortLabels)))
        {
            changed = true;
        }

        ImGui::Spacing();
        ImGui::SeparatorText("Production HUD");
        ImGui::SetNextItemWidth(190.0f * scale);
        if (ImGui::Combo("Sort Order##HudSort", &m_settings.hud_sort_idx, kHudSortLabels, IM_ARRAYSIZE(kHudSortLabels)))
        {
            changed = true;
        }
        ImGui::SetNextItemWidth(190.0f * scale);
        const char* max_fmt = (m_settings.hud_max_items == 0) ? "All" : "%d items";
        if (ImGui::SliderInt("Max Visible Items##HudMax",
                             &m_settings.hud_max_items,
                             0,
                             DashboardSettings::kMaxHudItemsLimit,
                             max_fmt))
        {
            changed = true;
        }

        ImGui::Spacing();
        ImGui::SeparatorText("Power Tracking");
        if (ImGui::Checkbox("Show Power Metrics (Gen / Use)##ShowPower", &m_settings.show_power))
        {
            changed = true;
        }
        ImGui::TextDisabled("Displays base electricity generation and consumption.");

        ImGui::Spacing();
        ImGui::SeparatorText("Idle Demotion");
        ImGui::SetNextItemWidth(190.0f * scale);
        if (ImGui::Combo("Demote Idle After##IdleDemote", &m_settings.idle_demote_idx, kIdleDemoteLabels, IM_ARRAYSIZE(kIdleDemoteLabels)))
        {
            changed = true;
        }
        ImGui::TextDisabled("Moves items with no production increase to the bottom.");

        ImGui::Spacing();
        ImGui::SeparatorText("Data Export");
        if (ImGui::Button("Export CSV"))
        {
            const std::time_t now = std::time(nullptr);
            std::tm tm_val{};
            char fname[64]{};
            if (localtime_s(&tm_val, &now) != 0 ||
                std::strftime(fname, sizeof(fname), "export_%Y%m%d_%H%M%S.csv", &tm_val) == 0)
            {
                std::snprintf(fname, sizeof(fname), "export_fallback.csv");
            }
            const std::filesystem::path out_path = m_logs_dir / fname;
            const size_t written = store.ExportCsv(out_path, m_settings.show_power);
            m_export_status = written > 0
                ? ("Exported " + std::to_string(written) + " rows -> logs/" + std::string(fname))
                : "Export failed or empty";
        }
        if (!m_export_status.empty())
        {
            ImGui::TextDisabled("%s", m_export_status.c_str());
        }

        ImGui::Spacing();
        ImGui::Separator();
        if (ImGui::Button("Reset Defaults"))
        {
            m_capturing_hotkey = false;
            m_settings.ResetDefaults();
            changed = true;
        }
        ImGui::SameLine();
        const bool esc_close = !m_capturing_hotkey && !esc_consumed && ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (ImGui::Button("Close") || esc_close || !open)
        {
            m_capturing_hotkey = false;
            ImGui::CloseCurrentPopup();
        }

        if (changed)
        {
            m_settings.Clamp();
            m_settings.Save(m_settings_path);
        }

        ImGui::EndPopup();
    }

    void DashboardUI::Render(const MetricStore& store,
                             bool bridge_active,
                             IconCache* icons,
                             float ui_scale,
                             const char* source_label)
    {
        if (!ImGui::GetCurrentContext())
        {
            return;
        }
        EnsureImPlotContext();
        const float scale = std::clamp(ui_scale, 0.75f, 2.5f);

        RefreshCacheIfNeeded(store);

        const auto& snap = m_cached_snap;

        // Auto-clear item selection if it is no longer present under the active Base/Facility filter
        if (!m_selected_item_id.empty())
        {
            const bool exists = std::any_of(
                snap.summary.begin(),
                snap.summary.end(),
                [&](const SummaryRow& r) { return r.item_id == m_selected_item_id; });
            if (!exists)
            {
                m_selected_item_id.clear();
            }
        }

        // Top filter bar (left-aligned labels for visual clarity)
        auto draw_left_label = [scale](const char* text, bool same_line_group) {
            if (same_line_group)
            {
                ImGui::SameLine(0.0f, 14.0f * scale);
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", text);
            ImGui::SameLine(0.0f, 6.0f * scale);
        };

        draw_left_label("Base", false);
        ImGui::SetNextItemWidth(165.0f * scale);
        const std::string base_preview = m_filter.base_camp_id.empty()
            ? (m_filter.aggregate_bases ? "Total (All Bases)" : "All Bases (Per Base)")
            : m_aliases.GetDisplayName(m_filter.base_camp_id);
        if (ImGui::BeginCombo("##Base", base_preview.c_str()))
        {
            if (ImGui::Selectable("Total (All Bases)", m_filter.base_camp_id.empty() && m_filter.aggregate_bases))
            {
                m_filter.base_camp_id.clear();
                m_filter.aggregate_bases = true;
            }
            if (snap.base_camp_ids.size() > 1)
            {
                if (ImGui::Selectable("All Bases (Per Base)", m_filter.base_camp_id.empty() && !m_filter.aggregate_bases))
                {
                    m_filter.base_camp_id.clear();
                    m_filter.aggregate_bases = false;
                }
            }
            for (const auto& base_id : snap.base_camp_ids)
            {
                const bool selected = (m_filter.base_camp_id == base_id);
                const std::string display = m_aliases.GetDisplayName(base_id) + "##" + base_id;
                if (ImGui::Selectable(display.c_str(), selected))
                {
                    m_filter.base_camp_id = base_id;
                    m_filter.aggregate_bases = false;
                }
            }
            ImGui::EndCombo();
        }

        if (!m_filter.base_camp_id.empty())
        {
            ImGui::SameLine();
            if (ImGui::Button("Rename"))
            {
                const std::string cur = m_aliases.GetDisplayName(m_filter.base_camp_id);
                std::snprintf(m_rename_buf, sizeof(m_rename_buf), "%s", cur.c_str());
                ImGui::OpenPopup("RenameBasePopup");
            }
            if (ImGui::BeginPopup("RenameBasePopup"))
            {
                ImGui::Text("Alias for %s", m_filter.base_camp_id.c_str());
                ImGui::SetNextItemWidth(180.0f * scale);
                const bool enter = ImGui::InputText("##AliasInput", m_rename_buf, sizeof(m_rename_buf), ImGuiInputTextFlags_EnterReturnsTrue);
                if (enter || ImGui::Button("Save"))
                {
                    m_aliases.SetAlias(m_filter.base_camp_id, m_rename_buf);
                    m_has_cache = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel"))
                {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }

        draw_left_label("Facility", true);
        ImGui::SetNextItemWidth(115.0f * scale);
        const char* cat_preview = m_filter.category.empty() ? "All" : m_filter.category.c_str();
        if (ImGui::BeginCombo("##Facility", cat_preview))
        {
            if (ImGui::Selectable("All", m_filter.category.empty()))
            {
                m_filter.category.clear();
            }
            for (const auto& cat : snap.categories)
            {
                const bool selected = (m_filter.category == cat);
                if (ImGui::Selectable(cat.c_str(), selected))
                {
                    m_filter.category = cat;
                }
            }
            ImGui::EndCombo();
        }

        draw_left_label("Metric", true);
        ImGui::SetNextItemWidth(145.0f * scale);
        ImGui::Combo("##Metric", &m_mode_idx, kModeLabels, IM_ARRAYSIZE(kModeLabels));

        draw_left_label("Window", true);
        ImGui::SetNextItemWidth(85.0f * scale);
        ImGui::Combo("##Window", &m_window_idx, kWindowLabels, IM_ARRAYSIZE(kWindowLabels));

        ImGui::SameLine(0.0f, 14.0f * scale);
        ImGui::Checkbox("Auto-Fit Y", &m_auto_fit_y);

        if (icons)
        {
            ImGui::SameLine();
            if (ImGui::Button("Reload Icons"))
            {
                icons->RequestClear();
            }
        }

        ImGui::SameLine();
        if (ImGui::Button("Settings"))
        {
            ImGui::OpenPopup("Dashboard Settings");
        }
        RenderSettingsModal(store, scale);

        if (!m_selected_item_id.empty())
        {
            ImGui::SameLine();
            const std::string clear_label =
                "Focus: " + GetItemDisplayName(m_selected_item_id, m_settings.item_lang_idx) + " [Clear]";
            if (ImGui::Button(clear_label.c_str()))
            {
                m_selected_item_id.clear();
            }
        }

        const char* display_source = (source_label && source_label[0] != '\0')
            ? source_label
            : (bridge_active ? "In-Memory Bridge" : "Waiting for Lua");
        ImGui::TextDisabled("Source: %s | Rows: %llu | Series: %zu | Cache rebuilds: %llu%s%s",
                            display_source,
                            static_cast<unsigned long long>(snap.total_rows_ingested),
                            snap.series.size(),
                            static_cast<unsigned long long>(m_snapshot_rebuilds),
                            m_export_status.empty() ? "" : " | ",
                            m_export_status.c_str());

        ImGui::Separator();

        // Top KPI cards
        RenderKpiCards(icons, scale);

        // Main ImPlot chart
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float plot_height = std::max(220.0f * scale, avail.y * 0.56f);

        const bool show_power_in_plot =
            (m_filter.category == "power") ||
            (m_selected_item_id == "PowerGen" || m_selected_item_id == "PowerUse");

        const char* y_label = show_power_in_plot ? "Power / min" : "Items / min";
        if (m_filter.mode == MetricMode::CumulativeTotal)
        {
            y_label = show_power_in_plot ? "Total Power" : "Total Produced";
        }
        else if (m_filter.mode == MetricMode::CurrentStock)
        {
            y_label = show_power_in_plot ? "Stored / Load" : "Current Stock";
        }

        if (ImPlot::BeginPlot("##ProductionPlot", ImVec2(-1.0f, plot_height)))
        {
            const ImPlotAxisFlags y_flags = m_auto_fit_y ? ImPlotAxisFlags_AutoFit : ImPlotAxisFlags_None;
            ImPlot::SetupAxes("Seconds Ago", y_label, ImPlotAxisFlags_None, y_flags);
            ImPlot::SetupAxisLimits(ImAxis_X1, -m_filter.window_sec, 0.0, ImGuiCond_Always);
            if (m_auto_fit_y)
            {
                ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, INFINITY);
            }

            for (const auto& s : snap.series)
            {
                if (s.rel_times.empty())
                {
                    continue;
                }
                if (!m_selected_item_id.empty() && s.item_id != m_selected_item_id)
                {
                    continue;
                }
                if (s.category == "power" && !show_power_in_plot)
                {
                    continue;
                }

                const int count = static_cast<int>(s.rel_times.size());
                const ImVec4 col = GetItemColor(s.item_id);
                const std::string plot_label = FormatPlotLabel(s, m_settings.item_lang_idx);

                ImPlotSpec shade_spec;
                shade_spec.FillColor = col;
                shade_spec.FillAlpha = 0.16f;
                ImPlot::PlotShaded(plot_label.c_str(), s.rel_times.data(), s.values.data(), count, 0.0, shade_spec);

                ImPlotSpec line_spec;
                line_spec.LineColor = col;
                line_spec.LineWeight = 2.0f;
                ImPlot::PlotLine(plot_label.c_str(), s.rel_times.data(), s.values.data(), count, line_spec);

                if (icons)
                {
                    const ImTextureID tex = icons->Get(s.item_id);
                    if (tex != static_cast<ImTextureID>(0))
                    {
                        const ImVec2 px = ImPlot::PlotToPixels(ImPlotPoint(s.rel_times.back(), s.values.back()));
                        const float half = 9.0f * scale;
                        ImPlot::PushPlotClipRect();
                        ImPlot::GetPlotDrawList()->AddImage(
                            tex,
                            ImVec2(px.x - half * 2.0f, px.y - half),
                            ImVec2(px.x, px.y + half));
                        ImPlot::PopPlotClipRect();
                    }
                }
            }

            ImPlot::EndPlot();
        }

        ImGui::Spacing();

        // Summary table
        const ImGuiTableFlags table_flags =
            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY;
        if (ImGui::BeginTable("##SummaryTable", 7, table_flags, ImVec2(0.0f, 0.0f)))
        {
            ImGui::TableSetupColumn("Base Camp");
            ImGui::TableSetupColumn("Facility");
            ImGui::TableSetupColumn("Item");
            ImGui::TableSetupColumn("1m Rate (/min)");
            ImGui::TableSetupColumn("5m Rate (/min)");
            ImGui::TableSetupColumn("Stock");
            ImGui::TableSetupColumn("Total Produced");
            ImGui::TableHeadersRow();

            for (size_t row_idx = 0; row_idx < snap.summary.size(); ++row_idx)
            {
                const auto& r = snap.summary[row_idx];
                if (!m_selected_item_id.empty() && r.item_id != m_selected_item_id)
                {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(row_idx));

                ImGui::TableSetColumnIndex(0);
                if (r.base_camp_id.empty())
                {
                    ImGui::TextUnformatted("Total");
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("Aggregated across all bases");
                    }
                }
                else
                {
                    const std::string base_name = m_aliases.GetDisplayName(r.base_camp_id);
                    ImGui::TextUnformatted(base_name.c_str());
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("ID: %s", r.base_camp_id.c_str());
                    }
                }

                ImGui::TableSetColumnIndex(1);
                if (r.is_idle)
                {
                    ImGui::TextDisabled("%s [Idle]", r.category.c_str());
                }
                else
                {
                    ImGui::TextUnformatted(r.category.c_str());
                }

                ImGui::TableSetColumnIndex(2);
                const ImTextureID row_tex = icons ? icons->Get(r.item_id) : static_cast<ImTextureID>(0);
                if (row_tex != static_cast<ImTextureID>(0))
                {
                    ImGui::Image(row_tex, ImVec2(16.0f * scale, 16.0f * scale));
                    ImGui::SameLine();
                }
                ImGui::PushStyleColor(ImGuiCol_Text, GetItemColor(r.item_id));
                const bool row_selected = (m_selected_item_id == r.item_id);
                const std::string row_item_label =
                    GetItemDisplayName(r.item_id, m_settings.item_lang_idx) + "##" + r.item_id;
                if (ImGui::Selectable(row_item_label.c_str(), row_selected, ImGuiSelectableFlags_None))
                {
                    m_selected_item_id = row_selected ? std::string{} : r.item_id;
                }
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::SetTooltip("%s", row_selected ? "Click to show all resources" : "Click to focus on this resource");
                }

                if (r.category == "power")
                {
                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%s", FormatCompactDouble(r.rate_per_min_1m).c_str());

                    ImGui::TableSetColumnIndex(4);
                    ImGui::Text("%s", FormatCompactDouble(r.rate_per_min_5m).c_str());

                    ImGui::TableSetColumnIndex(5);
                    if (r.item_id == "PowerUse")
                    {
                        ImGui::Text("%s/s", FormatCompactInt(r.current_stock).c_str());
                    }
                    else
                    {
                        ImGui::Text("%s", FormatCompactInt(r.current_stock).c_str());
                    }

                    ImGui::TableSetColumnIndex(6);
                    ImGui::Text("%s", FormatCompactInt(r.produced_total).c_str());
                }
                else
                {
                    ImGui::TableSetColumnIndex(3);
                    ImGui::Text("%.2f", r.rate_per_min_1m);

                    ImGui::TableSetColumnIndex(4);
                    ImGui::Text("%.2f", r.rate_per_min_5m);

                    ImGui::TableSetColumnIndex(5);
                    ImGui::Text("%lld", static_cast<long long>(r.current_stock));

                    ImGui::TableSetColumnIndex(6);
                    ImGui::Text("%lld", static_cast<long long>(r.produced_total));
                }
                ImGui::PopID();
            }

            ImGui::EndTable();
        }
    }
} // namespace LoggingTracker
