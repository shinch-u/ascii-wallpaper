#include "renderer.h"
#include "settings.h"
#include <d3dcompiler.h>
#include <dwmapi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;

static const char* kShaderSource = R"(
cbuffer Params : register(b0)
{
    float2 screenSize;
    float2 cellSize;
    float2 glyphSize;
    float glyphCount;
    float monochrome;
    float2 imageMin;
    float2 imageSize;
    float exposure;
    float toneGamma;
    float2 padding;
};

Texture2D<float4> videoTex : register(t0);
Texture2D<float> atlasTex : register(t1);
SamplerState linClamp : register(s0);

struct VSOut
{
    float4 pos : SV_POSITION;
};

VSOut VSMain(uint id : SV_VertexID)
{
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float4 PSMain(VSOut input) : SV_Target
{
    float2 pos = input.pos.xy;
    float2 cellIndex = floor(pos / cellSize);
    float2 cellTopLeft = cellIndex * cellSize;
    float2 localPx = pos - cellTopLeft - (cellSize - glyphSize) * 0.5;
    float2 local = localPx / glyphSize;

    float2 center = (cellTopLeft + cellSize * 0.5) / screenSize;
    float2 uv = (center - imageMin) / imageSize;
    float4 src = float4(0.0, 0.0, 0.0, 1.0);
    bool inside = uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0;
    if (inside)
        src = videoTex.SampleLevel(linClamp, uv, 0);

    float lum = dot(src.rgb, float3(0.2126, 0.7152, 0.0722));
    float mapped = pow(saturate(lum * exposure), toneGamma);
    float glyph = floor(mapped * (glyphCount - 1.0) + 0.5);

    float alpha = 0.0;
    if (inside && local.x >= 0.0 && local.x < 1.0 && local.y >= 0.0 && local.y < 1.0)
    {
        float2 auv = float2((glyph + local.x) / glyphCount, local.y);
        alpha = atlasTex.SampleLevel(linClamp, auv, 0).r;
    }

    float3 bg = float3(0.010, 0.014, 0.022);
    float3 rgb = saturate(src.rgb);
    float3 col = pow(rgb, float3(0.82, 0.82, 0.82)) * 1.16;
    float3 ink = lerp(col, float3(0.55, 0.93, 0.67), monochrome);
    ink = saturate(ink * (1.0 + 0.14 * (1.0 - monochrome)));
    float3 outc = lerp(bg, ink, alpha);
    return float4(outc, 1.0);
}
)";

struct alignas(16) Constants {
    float screenW, screenH;
    float cellW, cellH;
    float glyphW, glyphH;
    float glyphCount, monochrome;
    float imageMinX, imageMinY;
    float imageSizeX, imageSizeY;
    float exposure, toneGamma;
    float padding0, padding1;
};
static_assert(sizeof(Constants) == 64, "constant buffer layout");

Renderer::Renderer() = default;
Renderer::~Renderer() { releaseSwapchain(); }

bool Renderer::createDevice(std::wstring& error) {
    if (device_) return true;
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, ARRAYSIZE(levels),
                                   D3D11_SDK_VERSION, &device_, &got, &context_);
    if (FAILED(hr)) {
        error = L"Не удалось создать устройство Direct3D 11: " + hresultText(hr);
        return false;
    }
    ComPtr<ID3D11VideoDevice> vd;
    if (FAILED(device_.As(&vd))) {
        error = L"Видеокарта или драйвер не поддерживает D3D11 Video";
        device_.Reset(); context_.Reset();
        return false;
    }
    return true;
}

bool Renderer::ensurePipeline(std::wstring& error) {
    if (pipelineReady_) return true;
    if (!device_) { error = L"Графическое устройство не создано"; return false; }
    ComPtr<ID3DBlob> vsBlob, psBlob, log;
    HRESULT hr = D3DCompile(kShaderSource, strlen(kShaderSource), "ascii.hlsl", nullptr, nullptr, "VSMain", "vs_5_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &log);
    if (FAILED(hr)) {
        error = L"Ошибка компиляции вершинного шейдера: " + hresultText(hr);
        return false;
    }
    log.Reset();
    hr = D3DCompile(kShaderSource, strlen(kShaderSource), "ascii.hlsl", nullptr, nullptr, "PSMain", "ps_5_0",
                    D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &log);
    if (FAILED(hr)) {
        error = L"Ошибка компиляции пиксельного шейдера: " + hresultText(hr);
        return false;
    }
    hr = device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vertexShader_);
    if (FAILED(hr)) { error = L"Не удалось создать вершинный шейдер"; return false; }
    hr = device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &pixelShader_);
    if (FAILED(hr)) { error = L"Не удалось создать пиксельный шейдер"; return false; }

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = sizeof(Constants);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device_->CreateBuffer(&bd, nullptr, &constants_);
    if (FAILED(hr)) { error = L"Не удалось создать буфер параметров"; return false; }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MinLOD = 0; sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr = device_->CreateSamplerState(&sd, &sampler_);
    if (FAILED(hr)) { error = L"Не удалось создать сэмплер"; return false; }
    pipelineReady_ = true;
    return true;
}

void Renderer::destroyAtlas() {
    atlasView_.Reset();
    atlasTexture_.Reset();
    atlasGlyphHeight_ = 0;
}

bool Renderer::ensureAtlas(int glyphHeight, std::wstring& error) {
    glyphHeight = clampGlyphSize(glyphHeight);
    if (atlasTexture_ && atlasGlyphHeight_ == glyphHeight) return true;
    destroyAtlas();
    int gw = std::max(1, (int)std::lround(glyphHeight * 0.6));
    int gh = glyphHeight;
    // Rasterise at a larger size and box-filter down. This keeps 4–7 px glyphs legible
    // instead of relying on GDI hinting at tiny font heights.
    int ss = std::max(1, (32 + gh - 1) / gh);
    int rw = gw * ss, rh = gh * ss;
    std::string chars;
    for (int c = 33; c <= 126; ++c) chars.push_back((char)c);
    const int m = (int)chars.size();
    const int totalW = m * rw;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = totalW;
    bi.bmiHeader.biHeight = -rh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) { error = L"Не удалось создать контекст шрифта"; return false; }
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { DeleteDC(dc); error = L"Не удалось выделить атлас шрифта"; return false; }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HFONT font = CreateFontW(-rh, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    if (!font) { SelectObject(dc, oldBmp); DeleteObject(bmp); DeleteDC(dc); error = L"Не удалось создать шрифт Consolas"; return false; }
    HGDIOBJ oldFont = SelectObject(dc, font);
    memset(bits, 0, (size_t)totalW * rh * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    for (int i = 0; i < m; ++i) {
        wchar_t ch = (wchar_t)(unsigned char)chars[i];
        TextOutW(dc, i * rw, 0, &ch, 1);
    }
    GdiFlush();
    std::vector<uint8_t> coverage(m, 0);
    std::vector<int> order(m);
    for (int i = 0; i < m; ++i) {
        double sum = 0.0;
        for (int y = 0; y < rh; ++y) {
            const uint8_t* row = (const uint8_t*)bits + ((size_t)y * totalW + i * rw) * 4;
            for (int x = 0; x < rw; ++x) sum += row[x * 4 + 2];
        }
        coverage[i] = (uint8_t)std::clamp((int)std::lround(sum / ((double)rw * rh) * 2.5), 0, 255);
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return coverage[a] < coverage[b]; });
    std::vector<uint8_t> atlas((size_t)kGlyphCount * gw * gh, 0);
    for (int slot = 1; slot < kGlyphCount; ++slot) {
        int rank = (int)std::lround((double)(slot - 1) * (m - 1) / (kGlyphCount - 2));
        int srcIndex = order[std::clamp(rank, 0, m - 1)];
        for (int y = 0; y < gh; ++y) {
            uint8_t* dstRow = atlas.data() + (size_t)y * (kGlyphCount * gw) + (size_t)slot * gw;
            for (int x = 0; x < gw; ++x) {
                unsigned sum = 0;
                for (int sy = 0; sy < ss; ++sy) {
                    const uint8_t* srcRow = (const uint8_t*)bits + ((size_t)(y * ss + sy) * totalW + srcIndex * rw + x * ss) * 4;
                    for (int sx = 0; sx < ss; ++sx) sum += srcRow[sx * 4 + 2];
                }
                dstRow[x] = (uint8_t)((sum + (unsigned)(ss * ss) / 2) / (unsigned)(ss * ss));
            }
        }
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)(kGlyphCount * gw);
    td.Height = (UINT)gh;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = atlas.data();
    init.SysMemPitch = (UINT)td.Width;
    HRESULT hr = device_->CreateTexture2D(&td, &init, &atlasTexture_);
    if (FAILED(hr)) { error = L"Не удалось создать текстуру шрифта: " + hresultText(hr); return false; }
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = td.Format;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    hr = device_->CreateShaderResourceView(atlasTexture_.Get(), &sv, &atlasView_);
    if (FAILED(hr)) { destroyAtlas(); error = L"Не удалось создать представление шрифта"; return false; }
    atlasGlyphHeight_ = glyphHeight;
    glyphWidth_ = gw;
    return true;
}

bool Renderer::createSwapchain(HWND hwnd, int width, int height, bool composition, std::wstring& error) {
    releaseSwapchain();
    if (!device_ || !context_) { error = L"Графическое устройство не создано"; return false; }
    if (!hwnd || width <= 0 || height <= 0) { error = L"Некорректное окно обоев"; return false; }
    if (!ensurePipeline(error)) return false;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    HRESULT hr = device_.As(&dxgiDevice);
    if (SUCCEEDED(hr)) hr = dxgiDevice->GetAdapter(&adapter);
    if (FAILED(hr)) { error = L"Не удалось получить графический адаптер: " + hresultText(hr); return false; }
    ComPtr<ID3D11Texture2D> backBuffer;

    if (composition) {
        ComPtr<IDXGIFactory2> factory2;
        hr = adapter->GetParent(IID_PPV_ARGS(&factory2));
        if (FAILED(hr)) { error = L"Не удалось получить DXGI factory2: " + hresultText(hr); return false; }
        hr = DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice_));
        if (FAILED(hr)) { error = L"DirectComposition недоступен: " + hresultText(hr); return false; }
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = (UINT)width;
        sd.Height = (UINT)height;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        hr = factory2->CreateSwapChainForComposition(device_.Get(), &sd, nullptr, &compositionSwapchain_);
        if (FAILED(hr)) { releaseSwapchain(); error = L"Не удалось создать композиционную цепочку обоев: " + hresultText(hr); return false; }
        hr = dcompDevice_->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget_);
        if (SUCCEEDED(hr)) hr = dcompDevice_->CreateVisual(&dcompVisual_);
        if (SUCCEEDED(hr)) hr = dcompVisual_->SetContent(compositionSwapchain_.Get());
        if (SUCCEEDED(hr)) hr = dcompTarget_->SetRoot(dcompVisual_.Get());
        if (SUCCEEDED(hr)) hr = dcompDevice_->Commit();
        if (FAILED(hr)) { releaseSwapchain(); error = L"Не удалось подключить визуальный слой DirectComposition: " + hresultText(hr); return false; }
        hr = compositionSwapchain_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)backBuffer.GetAddressOf());
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &rtv_);
        if (FAILED(hr)) { releaseSwapchain(); error = L"Не удалось получить буфер композиции: " + hresultText(hr); return false; }
        composition_ = true;
    } else {
        ComPtr<IDXGIFactory1> factory;
        hr = adapter->GetParent(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) { error = L"Не удалось получить DXGI factory: " + hresultText(hr); return false; }
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 1;
        sd.BufferDesc.Width = (UINT)width;
        sd.BufferDesc.Height = (UINT)height;
        sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = factory->CreateSwapChain(device_.Get(), &sd, &swapchain_);
        if (FAILED(hr)) { error = L"Не удалось создать swap chain для обоев: " + hresultText(hr); return false; }
        factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        hr = swapchain_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)backBuffer.GetAddressOf());
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &rtv_);
        if (FAILED(hr)) { releaseSwapchain(); error = L"Не удалось получить буфер обоев: " + hresultText(hr); return false; }
        composition_ = false;
    }
    hwnd_ = hwnd; width_ = width; height_ = height;
    logLine(format(L"renderer swapchain ready: %s %dx%d", composition_ ? L"DirectComposition flip-discard" : L"DXGI hwnd discard", width, height));
    return true;
}

void Renderer::releaseSwapchain() {
    if (dcompTarget_) dcompTarget_->SetRoot(nullptr);
    if (dcompDevice_) dcompDevice_->Commit();
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    compositionSwapchain_.Reset();
    rtv_.Reset();
    swapchain_.Reset();
    composition_ = false;
    hwnd_ = nullptr;
    width_ = height_ = 0;
}

void Renderer::waitForNextFrame() {
    DwmFlush();
}

bool Renderer::renderFrame(ID3D11ShaderResourceView* source, int sourceWidth, int sourceHeight,
                           const Appearance& look, std::wstring& error) {
    if (!rtv_ || !source || sourceWidth <= 0 || sourceHeight <= 0) {
        error = L"Обои не готовы к отрисовке";
        return false;
    }
    if (!ensurePipeline(error)) return false;
    int glyphH = clampGlyphSize(look.glyphSize);
    if (!ensureAtlas(glyphH, error)) return false;
    int gw = glyphWidth_;
    int density = std::clamp(look.densityPercent, 55, 200);
    int baseCols = std::max(1, (int)std::ceil((double)width_ / gw));
    int baseRows = std::max(1, (int)std::ceil((double)height_ / glyphH));
    int cols = std::max(1, (int)std::lround(baseCols * density / 100.0));
    int rows = std::max(1, (int)std::lround(baseRows * density / 100.0));
    double cellW = (double)width_ / cols, cellH = (double)height_ / rows;
    // Above 100 % the grid becomes tighter than the nominal font box. Shrink the drawn
    // glyph proportionally instead of letting neighbouring characters overlap.
    double fit = std::min({ 1.0, cellW / gw, cellH / glyphH });
    double drawGW = gw * fit, drawGH = glyphH * fit;
    info_.columns = cols; info_.rows = rows;
    info_.glyphWidth = std::max(1, (int)std::lround(drawGW));
    info_.glyphHeight = std::max(1, (int)std::lround(drawGH));

    double screenAspect = (double)width_ / height_;
    double mediaAspect = (double)sourceWidth / sourceHeight;
    float rectW = 1.0f, rectH = 1.0f;
    switch (look.fitMode) {
    case 1: // contain: whole picture, centered, dark margins
        if (mediaAspect > screenAspect) rectH = (float)(screenAspect / mediaAspect);
        else rectW = (float)(mediaAspect / screenAspect);
        break;
    case 2: // stretch: ignore aspect ratio
        rectW = rectH = 1.0f;
        break;
    case 3: // center at the original pixel size
        rectW = (float)((double)sourceWidth / width_);
        rectH = (float)((double)sourceHeight / height_);
        break;
    default: // fill: cover the screen and crop the overflow symmetrically
        if (mediaAspect > screenAspect) rectW = (float)(mediaAspect / screenAspect);
        else rectH = (float)(screenAspect / mediaAspect);
        break;
    }
    float rectX = (1.0f - rectW) * 0.5f;
    float rectY = (1.0f - rectH) * 0.5f;

    D3D11_MAPPED_SUBRESOURCE mapped{};
    HRESULT hr = context_->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
    if (FAILED(hr)) { error = L"Не удалось обновить параметры отрисовки: " + hresultText(hr); return false; }
    Constants c{};
    c.screenW = (float)width_; c.screenH = (float)height_;
    c.cellW = (float)cellW; c.cellH = (float)cellH;
    c.glyphW = (float)drawGW; c.glyphH = (float)drawGH;
    c.glyphCount = (float)kGlyphCount;
    c.monochrome = look.mono ? 1.0f : 0.0f;
    c.imageMinX = rectX; c.imageMinY = rectY;
    c.imageSizeX = rectW; c.imageSizeY = rectH;
    c.exposure = 1.32f; c.toneGamma = 0.72f;
    c.padding0 = c.padding1 = 0.0f;
    memcpy(mapped.pData, &c, sizeof(c));
    context_->Unmap(constants_.Get(), 0);

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0; vp.TopLeftY = 0;
    vp.Width = (float)width_; vp.Height = (float)height_; vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);
    ID3D11RenderTargetView* rt = rtv_.Get();
    context_->OMSetRenderTargets(1, &rt, nullptr);
    context_->IASetInputLayout(nullptr);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->VSSetShader(vertexShader_.Get(), nullptr, 0);
    context_->PSSetShader(pixelShader_.Get(), nullptr, 0);
    ID3D11Buffer* cb = constants_.Get();
    context_->PSSetConstantBuffers(0, 1, &cb);
    ID3D11ShaderResourceView* views[2] = { source, atlasView_.Get() };
    context_->PSSetShaderResources(0, 2, views);
    ID3D11SamplerState* samp = sampler_.Get();
    context_->PSSetSamplers(0, 1, &samp);
    context_->Draw(3, 0);
    ID3D11ShaderResourceView* nulls[2] = { nullptr, nullptr };
    context_->PSSetShaderResources(0, 2, nulls);
    // Queue the frame without waiting for vblank. The controller paces both composition
    // and blt-model paths with waitForNextFrame() once per refresh interval.
    hr = composition_ ? compositionSwapchain_->Present(0, 0) : swapchain_->Present(0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        error = L"Графическое устройство было сброшено: " + hresultText(hr);
        return false;
    }
    if (FAILED(hr)) { error = L"Не удалось показать кадр: " + hresultText(hr); return false; }
    return true;
}
