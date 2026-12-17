#include <Mod/CppUserModBase.hpp>
#include <LuaMadeSimple/LuaMadeSimple.hpp>

#include "base_alias.hpp"
#include "metric_store.hpp"
#include "mod_meta.hpp"
#include "module_pin.hpp"
#include "overlay_window.hpp"

#include <Windows.h>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>

namespace LoggingTracker
{
    class DashboardMod;
    static std::shared_mutex g_mod_mutex;
    static DashboardMod* g_active_mod{nullptr};

    static std::filesystem::path ResolveModRoot()
    {
        HMODULE hmod = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&ResolveModRoot),
                &hmod) &&
            hmod)
        {
            wchar_t buf[MAX_PATH]{};
            const DWORD len = GetModuleFileNameW(hmod, buf, MAX_PATH);
            if (len > 0 && len < MAX_PATH)
            {
                return std::filesystem::path(buf).parent_path().parent_path();
            }
        }
        return std::filesystem::path("Mods") / "LoggingTracker";
    }

    class DashboardMod : public RC::CppUserModBase
    {
      private:
        std::filesystem::path m_mod_root;
        MetricStore m_store;
        BaseAliasStore m_aliases;
        std::atomic<bool> m_bridge_active{false};
        std::unique_ptr<OverlayWindow> m_overlay;

        static int LuaPushMetric(const RC::LuaMadeSimple::Lua& lua)
        {
            std::shared_lock<std::shared_mutex> lock(g_mod_mutex);
            auto* mod = g_active_mod;
            if (!mod)
            {
                return 0;
            }

            try
            {
                if (lua.get_stack_size() < 8 ||
                    !lua.is_string(1) || !lua.is_string(2) || !lua.is_string(3) || !lua.is_string(4) ||
                    !lua.is_number(5) || !lua.is_number(6) || !lua.is_number(7) || !lua.is_number(8))
                {
                    return 0;
                }

                MetricRow row;
                row.epoch_sec = static_cast<double>(std::time(nullptr));
                row.base_camp_id = std::string(lua.get_string());
                row.facility_category = std::string(lua.get_string());
                row.map_object_id = std::string(lua.get_string());
                row.item_id = std::string(lua.get_string());
                row.current_stock = lua.get_integer();
                row.produced_delta = lua.get_integer();
                row.produced_total = lua.get_integer();
                row.rate_per_sec = lua.get_number();

                mod->PushFromBridge(row);
            }
            catch (...)
            {
            }
            return 0;
        }

        static int LuaResetStore(const RC::LuaMadeSimple::Lua&)
        {
            std::shared_lock<std::shared_mutex> lock(g_mod_mutex);
            auto* mod = g_active_mod;
            if (!mod)
            {
                return 0;
            }
            try
            {
                mod->ResetFromBridge();
            }
            catch (...)
            {
            }
            return 0;
        }

        static int LuaSetSourceLabel(const RC::LuaMadeSimple::Lua& lua)
        {
            std::shared_lock<std::shared_mutex> lock(g_mod_mutex);
            auto* mod = g_active_mod;
            if (!mod)
            {
                return 0;
            }
            try
            {
                if (lua.get_stack_size() >= 1 && lua.is_string(1))
                {
                    mod->SetSourceLabelFromBridge(std::string(lua.get_string()));
                }
            }
            catch (...)
            {
            }
            return 0;
        }

        void SetSourceLabelFromBridge(std::string label)
        {
            if (m_overlay)
            {
                m_overlay->SetSourceLabel(std::move(label));
            }
        }

        void PushFromBridge(const MetricRow& row)
        {
            if (!m_bridge_active.load(std::memory_order_relaxed))
            {
                m_bridge_active.store(true, std::memory_order_release);
            }
            m_store.PushRow(row);
        }

        void ResetFromBridge()
        {
            if (!m_bridge_active.load(std::memory_order_relaxed))
            {
                m_bridge_active.store(true, std::memory_order_release);
            }
            m_store.Clear();
        }

      public:
        DashboardMod()
            : CppUserModBase(),
              m_mod_root(ResolveModRoot()),
              m_store(3600),
              m_aliases(m_mod_root / "config" / "bases.ini")
        {
            ModName = Meta::kModNameW;
            ModVersion = Meta::kModVersionW;
            ModDescription = Meta::kModDescriptionW;
            ModAuthors = Meta::kModAuthorW;

            static std::once_flag s_pin_flag;
            std::call_once(s_pin_flag, []() {
                PinModuleByAddress(reinterpret_cast<const void*>(&DashboardMod::LuaPushMetric));
            });

            m_overlay = std::make_unique<OverlayWindow>(
                m_store,
                m_bridge_active,
                m_aliases,
                m_mod_root / "logs",
                m_mod_root / "assets" / "icons");
            m_overlay->Start();

            {
                std::unique_lock<std::shared_mutex> lock(g_mod_mutex);
                g_active_mod = this;
            }
        }

        ~DashboardMod() override
        {
            {
                std::unique_lock<std::shared_mutex> lock(g_mod_mutex);
                g_active_mod = nullptr;
            }
            if (m_overlay)
            {
                m_overlay->Stop();
            }
        }

        auto on_lua_start(RC::LuaMadeSimple::Lua& lua,
                          RC::LuaMadeSimple::Lua& main_lua,
                          RC::LuaMadeSimple::Lua& async_lua,
                          RC::LuaMadeSimple::Lua* hook_lua) -> void override
        {
            const RC::LuaMadeSimple::Lua::LuaFunction push_fn = &DashboardMod::LuaPushMetric;
            const RC::LuaMadeSimple::Lua::LuaFunction reset_fn = &DashboardMod::LuaResetStore;
            const RC::LuaMadeSimple::Lua::LuaFunction label_fn = &DashboardMod::LuaSetSourceLabel;
            lua.register_function("LoggingTracker_PushMetric", push_fn);
            main_lua.register_function("LoggingTracker_PushMetric", push_fn);
            async_lua.register_function("LoggingTracker_PushMetric", push_fn);
            lua.register_function("LoggingTracker_Reset", reset_fn);
            main_lua.register_function("LoggingTracker_Reset", reset_fn);
            async_lua.register_function("LoggingTracker_Reset", reset_fn);
            lua.register_function("LoggingTracker_SetSourceLabel", label_fn);
            main_lua.register_function("LoggingTracker_SetSourceLabel", label_fn);
            async_lua.register_function("LoggingTracker_SetSourceLabel", label_fn);
            if (hook_lua)
            {
                hook_lua->register_function("LoggingTracker_PushMetric", push_fn);
                hook_lua->register_function("LoggingTracker_Reset", reset_fn);
                hook_lua->register_function("LoggingTracker_SetSourceLabel", label_fn);
            }
        }
    };
} // namespace LoggingTracker

extern "C"
{
    __declspec(dllexport) RC::CppUserModBase* start_mod()
    {
        return new LoggingTracker::DashboardMod();
    }

    __declspec(dllexport) void uninstall_mod(RC::CppUserModBase* mod)
    {
        delete mod;
    }
}
