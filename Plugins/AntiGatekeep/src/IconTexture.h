#pragma once
// Loads an image file (PNG, or any format Windows decodes) into a D3D11 texture ImGui can draw.
// Call it from the overlay drawing callback. The view is deliberately never released: the current
// frame's draw data may still point at it when the plugin is switched off, and the few small icons
// are loaded only once.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d11.h>
#include <wincodec.h>

#include <filesystem>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace IconTexture {

namespace detail {
template <typename T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};
}  // namespace detail

// nullptr when the file is missing or cannot be decoded.
inline ID3D11ShaderResourceView* Load(void* d3dDevice, const std::filesystem::path& file) {
    std::error_code ec;
    if (!d3dDevice || !std::filesystem::is_regular_file(file, ec)) return nullptr;

    ID3D11ShaderResourceView* view = nullptr;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        detail::Com<IWICImagingFactory>    factory;
        detail::Com<IWICBitmapDecoder>     decoder;
        detail::Com<IWICBitmapFrameDecode> frame;
        detail::Com<IWICFormatConverter>   rgba;
        UINT w = 0, h = 0;
        const bool decoded =
            SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_IWICImagingFactory, reinterpret_cast<void**>(&factory))) &&
            SUCCEEDED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                         WICDecodeMetadataCacheOnDemand, &decoder)) &&
            SUCCEEDED(decoder->GetFrame(0, &frame)) &&
            SUCCEEDED(factory->CreateFormatConverter(&rgba)) &&
            SUCCEEDED(rgba->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                       nullptr, 0.0, WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(rgba->GetSize(&w, &h)) && w > 0 && h > 0 && w <= 1024 && h <= 1024;
        std::vector<BYTE> pixels(decoded ? static_cast<size_t>(w) * h * 4 : 0);
        if (decoded && SUCCEEDED(rgba->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data()))) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = w;
            desc.Height = h;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA data{};
            data.pSysMem = pixels.data();
            data.SysMemPitch = w * 4;
            auto* device = static_cast<ID3D11Device*>(d3dDevice);
            detail::Com<ID3D11Texture2D> texture;
            if (SUCCEEDED(device->CreateTexture2D(&desc, &data, &texture))) {
                if (FAILED(device->CreateShaderResourceView(texture.p, nullptr, &view))) view = nullptr;
            }
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return view;
}

}  // namespace IconTexture
