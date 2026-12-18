#include "gfx/Bow.h"

#include "gfx/BowShader.inc"

namespace gfx {

namespace {

struct Frame {  // Bow.hlsl
    float size[2];
    float time, paper;
    float light[4];
    float base[4];
};

}  // namespace

bool Bow::Prepare(UINT w, UINT h) {
    Gpu& gpu = Gpu::Get();
    if (!gpu.Ready()) return false;
    ID3D11Device* device = gpu.D3D();
    if (generation_ != gpu.Generation()) {
        *this = {};
        generation_ = gpu.Generation();
        D3D11_BUFFER_DESC desc{sizeof(Frame), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        if (FAILED(device->CreateVertexShader(kBowVs, sizeof(kBowVs), nullptr, &vs_)) ||
            FAILED(device->CreatePixelShader(kBowPs, sizeof(kBowPs), nullptr, &ps_)) ||
            FAILED(device->CreateBuffer(&desc, nullptr, &frame_)))
            return false;
    }
    if (!frame_) return false;  // this device can't
    if (bitmap_ && w == w_ && h == h_) return true;
    bitmap_.Reset();
    target_.Reset();
    w_ = w;
    h_ = h;
    const D3D11_TEXTURE2D_DESC desc{w, h / 2, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT,
                                    D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGISurface> surface;
    const D2D1_BITMAP_PROPERTIES1 props{{DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED}, 96, 96, D2D1_BITMAP_OPTIONS_NONE, nullptr};
    return SUCCEEDED(device->CreateTexture2D(&desc, nullptr, &texture)) &&
           SUCCEEDED(device->CreateRenderTargetView(texture.Get(), nullptr, &target_)) && SUCCEEDED(texture.As(&surface)) &&
           SUCCEEDED(gpu.Ctx()->CreateBitmapFromDxgiSurface(surface.Get(), &props, &bitmap_));
}

void Bow::Render(UINT w, UINT h, float seconds, const std::array<float, 3>& light, D2D1_COLOR_F base, bool paper) {
    if (w < 2 || h < 2 || !Prepare(w, h)) return;
    ComPtr<ID3D11DeviceContext> ctx;
    Gpu::Get().D3D()->GetImmediateContext(&ctx);
    const Frame frame{{static_cast<float>(w), static_cast<float>(h)}, seconds, paper ? 1.0f : 0.0f,
                      {light[0], light[1], light[2], 0}, {base.r, base.g, base.b, 1}};
    ctx->UpdateSubresource(frame_.Get(), 0, nullptr, &frame, 0, 0);
    const D3D11_VIEWPORT view{0, 0, static_cast<float>(w), static_cast<float>(h / 2), 0, 1};
    ctx->ClearState();
    ctx->RSSetViewports(1, &view);
    ctx->OMSetRenderTargets(1, target_.GetAddressOf(), nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, frame_.GetAddressOf());
    ctx->Draw(3, 0);
    ctx->ClearState();
}

}  // namespace gfx
