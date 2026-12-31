#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <Base/NumericLimits.h>

// 밝기의 분포를 바꾸는 조정 노드다(Docs/Design/TextureGraph.ko.md 5.4절).
namespace rocks::texturegraph {

namespace {

// 나눗셈에 쓰는 가장 좁은 범위다.
constexpr float MinToneRange = 1.0e-4f;

// Position이 0이면 모두 검정, 1이면 모두 흰색이다. Contrast는 그 사이의 경계가 얼마나 날카로운지다.
Result<void> RunHistogramScan(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const float range = math::Max(1.0f - Saturate(call.Float(2)), MinToneRange);
    const float start = (1.0f - Saturate(call.Float(1))) * (1.0f + range) - range;
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        return GrayColor(Saturate((image.At(x, y).Luminance() - start) / range));
    });
}

Result<void> RunAutoLevels(const TextureNodeCall& call, TextureImage& out) noexcept {
    float lowest = NumericLimits<float>::Max();
    float highest = -NumericLimits<float>::Max();
    for (const LinearColor& color : call.images[0]->Texels()) {
        const float value = color.Luminance();
        lowest = value < lowest ? value : lowest;
        highest = value > highest ? value : highest;
    }

    // 색 하나인 그림은 늘릴 범위가 없으므로 그대로 둔다.
    const bool flat = !(highest - lowest > MinToneRange);
    const float offset = flat ? 0.0f : lowest;
    const float scale = flat ? 1.0f : 1.0f / (highest - lowest);
    const TexturePixelReader image(*call.images[0]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        return LinearColor((color.r - offset) * scale, (color.g - offset) * scale,
                           (color.b - offset) * scale, color.a);
    });
}

LinearColor BlendToneStops(const LinearColor& from, const LinearColor& to, float start, float end,
                           float value) noexcept {
    const float alpha = end - start > MinToneRange ? Saturate((value - start) / (end - start))
                                                   : (value >= end ? 1.0f : 0.0f);
    return from * (1.0f - alpha) + to * alpha;
}

Result<void> RunGradientMap(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const LinearColor colors[] = {call.Color(1), call.Color(2), call.Color(3), call.Color(4)};
    const float second = Saturate(call.Float(5));
    const float third = math::Max(Saturate(call.Float(6)), second);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const float value = Saturate(image.At(x, y).Luminance());
        if (value < second) {
            return BlendToneStops(colors[0], colors[1], 0.0f, second, value);
        }

        return value < third ? BlendToneStops(colors[1], colors[2], second, third, value)
                             : BlendToneStops(colors[2], colors[3], third, 1.0f, value);
    });
}

Result<void> RunPosterize(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const auto levels = static_cast<float>(math::Max(call.Count(1), 2u));
    const auto step = [levels](float value) noexcept {
        const float index = platform::PlatformMath::Floor(Saturate(value) * levels);
        return math::Min(index, levels - 1.0f) / (levels - 1.0f);
    };
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        return LinearColor(step(color.r), step(color.g), step(color.b), color.a);
    });
}

} // namespace

Result<void> RunTextureToneNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    switch (call.op) {
    case TextureNodeOp::HistogramScan:
        return RunHistogramScan(call, out);
    case TextureNodeOp::AutoLevels:
        return RunAutoLevels(call, out);
    case TextureNodeOp::GradientMap:
        return RunGradientMap(call, out);
    case TextureNodeOp::Posterize:
        return RunPosterize(call, out);
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

} // namespace rocks::texturegraph
