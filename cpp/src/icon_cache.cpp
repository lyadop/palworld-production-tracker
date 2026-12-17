#include "icon_cache.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <wincodec.h>

#include <cstdint>
#include <vector>

namespace LoggingTracker
{
    using Microsoft::WRL::ComPtr;

    IconCache::IconCache(ID3D11Device* device, std::filesystem::path icons_dir)
        : m_device(device), m_icons_dir(std::move(icons_dir))
    {
        const HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(com_hr))
        {
            m_com_initialized = true;
        }
        // S_FALSE or RPC_E_CHANGED_MODE means COM is already initialized on this thread.
        if (SUCCEEDED(com_hr) || com_hr == RPC_E_CHANGED_MODE)
        {
            CoCreateInstance(
                CLSID_WICImagingFactory,
                nullptr,
                CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&m_wic_factory));
        }
    }

    IconCache::~IconCache()
    {
        Clear();
        m_wic_factory.Reset();
        if (m_com_initialized)
        {
            CoUninitialize();
            m_com_initialized = false;
        }
    }

    void IconCache::FlushPendingClear()
    {
        if (m_pending_clear)
        {
            Clear();
            m_pending_clear = false;
        }
    }

    void IconCache::Clear()
    {
        m_cache.clear();
        m_loaded_count = 0;
    }

    namespace
    {
        bool IsSafeIconStem(const std::string& item_id)
        {
            if (item_id.empty() || item_id == "." || item_id == "..")
            {
                return false;
            }
            for (unsigned char ch : item_id)
            {
                if (ch < 0x20 || ch == '/' || ch == '\\' || ch == ':' ||
                    ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
                {
                    return false;
                }
            }
            return true;
        }
    } // namespace

    ImTextureID IconCache::Get(const std::string& item_id)
    {
        if (!IsSafeIconStem(item_id) || !m_device || !m_wic_factory)
        {
            return static_cast<ImTextureID>(0);
        }

        const auto it = m_cache.find(item_id);
        if (it != m_cache.end())
        {
            return reinterpret_cast<ImTextureID>(it->second.Get());
        }

        ComPtr<ID3D11ShaderResourceView> srv;
        std::error_code ec;
        const std::filesystem::path png_path = m_icons_dir / (item_id + ".png");
        if (std::filesystem::exists(png_path, ec) && !ec)
        {
            srv = LoadTextureFromFile(png_path);
        }
        else
        {
            ec.clear();
            const std::filesystem::path jpg_path = m_icons_dir / (item_id + ".jpg");
            if (std::filesystem::exists(jpg_path, ec) && !ec)
            {
                srv = LoadTextureFromFile(jpg_path);
            }
        }

        ID3D11ShaderResourceView* raw = srv.Get();
        m_cache.emplace(item_id, std::move(srv));
        if (raw)
        {
            ++m_loaded_count;
        }
        return reinterpret_cast<ImTextureID>(raw);
    }

    ComPtr<ID3D11ShaderResourceView> IconCache::LoadTextureFromFile(const std::filesystem::path& path)
    {
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(m_wic_factory->CreateDecoderFromFilename(
                path.c_str(),
                nullptr,
                GENERIC_READ,
                WICDecodeMetadataCacheOnDemand,
                &decoder)) ||
            !decoder)
        {
            return nullptr;
        }

        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame)) || !frame)
        {
            return nullptr;
        }

        UINT width = 0;
        UINT height = 0;
        if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0 || width > 1024 || height > 1024)
        {
            return nullptr;
        }

        ComPtr<IWICFormatConverter> converter;
        if (FAILED(m_wic_factory->CreateFormatConverter(&converter)) || !converter)
        {
            return nullptr;
        }

        if (FAILED(converter->Initialize(
                frame.Get(),
                GUID_WICPixelFormat32bppRGBA,
                WICBitmapDitherTypeNone,
                nullptr,
                0.0,
                WICBitmapPaletteTypeCustom)))
        {
            return nullptr;
        }

        const UINT stride = width * 4;
        std::vector<uint8_t> pixels(static_cast<size_t>(stride) * height);
        if (FAILED(converter->CopyPixels(
                nullptr,
                stride,
                static_cast<UINT>(pixels.size()),
                pixels.data())))
        {
            return nullptr;
        }

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init_data{};
        init_data.pSysMem = pixels.data();
        init_data.SysMemPitch = stride;

        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(m_device->CreateTexture2D(&desc, &init_data, &tex)) || !tex)
        {
            return nullptr;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc{};
        srv_desc.Format = desc.Format;
        srv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv_desc.Texture2D.MipLevels = 1;

        ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(m_device->CreateShaderResourceView(tex.Get(), &srv_desc, &srv)))
        {
            return nullptr;
        }
        return srv;
    }
} // namespace LoggingTracker
