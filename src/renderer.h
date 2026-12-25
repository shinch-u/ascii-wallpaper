#pragma once
#include "common.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <string>

struct Appearance {
    bool mono = false;
    int glyphSize = 16;
    int densityPercent = 100;
    int fitMode = 0; // 0 fill/crop, 1 contain, 2 stretch, 3 center at original pixels
};

struct RenderInfo {
    int columns = 0;
    int rows = 0;
    int glyphWidth = 0;
    int glyphHeight = 0;
};

class Renderer {
public:
    Renderer();
    ~Renderer();

    bool createDevice(std::wstring& error);
    bool createSwapchain(HWND hwnd, int width, int height, bool composition, std::wstring& error);
    void releaseSwapchain();
    void waitForNextFrame();
    bool renderFrame(ID3D11ShaderResourceView* source, int sourceWidth, int sourceHeight,
                     const Appearance& look, std::wstring& error);

    ID3D11Device* device() const { return device_.Get(); }
    ID3D11DeviceContext* context() const { return context_.Get(); }
    int width() const { return width_; }
    int height() const { return height_; }
    HWND hwnd() const { return hwnd_; }
    const RenderInfo& info() const { return info_; }

private:
    bool ensurePipeline(std::wstring& error);
    bool ensureAtlas(int glyphHeight, std::wstring& error);
    void destroyAtlas();

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapchain_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> compositionSwapchain_;
    Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> dcompTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> dcompVisual_;
    bool composition_ = false;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertexShader_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixelShader_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> atlasTexture_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> atlasView_;
    HWND hwnd_ = nullptr;
    int width_ = 0, height_ = 0;
    int atlasGlyphHeight_ = 0;
    int glyphWidth_ = 0;
    static constexpr int kGlyphCount = 20;
    bool pipelineReady_ = false;
    RenderInfo info_;
};
