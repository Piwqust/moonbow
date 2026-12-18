#pragma once
#include "gfx/Gpu.h"

#include <array>

namespace gfx {

// The moonbow over the first-run window: three bands of light, drawn by a pixel shader (Bow.hlsl) into a bitmap.
// UI thread only.
class Bow {
public:
    // Draws one frame for a window of `w` x `h` pixels. `light`: 0..1 for the inner, middle and outer band. Not
    // between BeginDraw and EndDraw: it uses the device D2D draws with.
    void Render(UINT w, UINT h, float seconds, const std::array<float, 3>& light, D2D1_COLOR_F base, bool paper);
    // The upper half of that window; null when nothing is drawn on the current device.
    ID2D1Bitmap* Bitmap() const { return generation_ == Gpu::Get().Generation() ? bitmap_.Get() : nullptr; }

private:
    bool Prepare(UINT w, UINT h);

    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11Buffer> frame_;
    ComPtr<ID3D11RenderTargetView> target_;
    ComPtr<ID2D1Bitmap1> bitmap_;
    UINT w_ = 0, h_ = 0;
    uint32_t generation_ = 0;
};

}  // namespace gfx
