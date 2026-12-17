#pragma once

#include <imgui.h>
#include <wrl/client.h>

#include <filesystem>
#include <string>
#include <unordered_map>

struct ID3D11Device;
struct ID3D11ShaderResourceView;
struct IWICImagingFactory;

namespace LoggingTracker
{
    class IconCache
    {
      public:
        IconCache(ID3D11Device* device, std::filesystem::path icons_dir);
        ~IconCache();

        IconCache(const IconCache&) = delete;
        IconCache& operator=(const IconCache&) = delete;

        // Returns an ImTextureID (ID3D11ShaderResourceView*) or 0 if no icon file exists.
        ImTextureID Get(const std::string& item_id);

        // Defers texture release until FlushPendingClear() after frame presentation.
        void RequestClear() { m_pending_clear = true; }
        void FlushPendingClear();

        // Releases cached textures immediately (call only when no draw list references them).
        void Clear();

        size_t GetLoadedCount() const { return m_loaded_count; }

      private:
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> LoadTextureFromFile(const std::filesystem::path& path);

        ID3D11Device* m_device{nullptr};
        Microsoft::WRL::ComPtr<IWICImagingFactory> m_wic_factory;
        bool m_com_initialized{false};
        bool m_pending_clear{false};
        std::filesystem::path m_icons_dir;
        std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> m_cache;
        size_t m_loaded_count{0};
    };
} // namespace LoggingTracker
