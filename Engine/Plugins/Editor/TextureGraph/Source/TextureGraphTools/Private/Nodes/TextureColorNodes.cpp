#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <TextureGraphTools/TextureNodeOptions.h>

// 화소 하나씩 계산하는 수식, 조정, 채널, 합성 노드다(Docs/Design/TextureGraph.ko.md 5.3절–5.5절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

// 빨강, 초록, 파랑마다 combine한 색이다. 알파는 left의 것이다.
template <typename Combine>
Result<void> CombineInputs(const TextureNodeCall& call, TextureImage& out,
                           Combine&& combine) noexcept {
    const TexturePixelReader left(*call.images[0]);
    const TexturePixelReader right(*call.images[1]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& a = left.At(x, y);
        const LinearColor& b = right.At(x, y);
        return LinearColor(combine(a.r, b.r), combine(a.g, b.g), combine(a.b, b.b), a.a);
    });
}

// 빨강, 초록, 파랑마다 adjust한 색이다. 알파는 그대로다.
template <typename Adjust>
Result<void> AdjustInput(const TextureNodeCall& call, TextureImage& out, Adjust&& adjust) noexcept {
    const TexturePixelReader image(*call.images[0]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        return LinearColor(adjust(color.r), adjust(color.g), adjust(color.b), color.a);
    });
}

// 음수의 거듭제곱은 0으로 본다.
float PowerOf(float base, float exponent) noexcept {
    return base > 0.0f ? PlatformMath::Pow(base, exponent) : (exponent == 0.0f ? 1.0f : 0.0f);
}

Result<void> RunLerp(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader from(*call.images[0]);
    const TexturePixelReader to(*call.images[1]);
    const TexturePixelReader alpha(*call.images[2]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const float t = alpha.At(x, y).r;
        return from.At(x, y) * (1.0f - t) + to.At(x, y) * t;
    });
}

Result<void> RunHueSaturation(const TextureNodeCall& call, TextureImage& out) noexcept {
    constexpr float HueCircle = 360.0f;
    const TexturePixelReader image(*call.images[0]);
    const float shift = call.Float(1) / HueCircle;
    const float saturation = call.Float(2);
    const float value = call.Float(3);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        LinearColor hsv = image.At(x, y).LinearRGBToHSV();
        hsv.r = WrapUnit(hsv.r / HueCircle + shift) * HueCircle;
        hsv.g = Saturate(hsv.g * saturation);
        hsv.b *= value;
        return hsv.HSVToLinearRGB();
    });
}

Result<void> RunLevels(const TextureNodeCall& call, TextureImage& out) noexcept {
    const float inBlack = call.Float(1);
    const float inRange = call.Float(2) - inBlack;
    const float exponent = 1.0f / math::Max(call.Float(3), math::KindaSmallNumber<float>);
    const float outBlack = call.Float(4);
    const float outRange = call.Float(5) - outBlack;
    return AdjustInput(call, out, [&](float value) noexcept {
        // 입력 범위가 없으면 그 값에서 갈리는 두 색이다.
        const float unit = inRange != 0.0f ? Saturate((value - inBlack) / inRange)
                                           : (value >= inBlack ? 1.0f : 0.0f);
        return outBlack + PowerOf(unit, exponent) * outRange;
    });
}

Result<void> RunThreshold(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const float threshold = call.Float(1);
    const float softness = call.Float(2);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const float distance = image.At(x, y).Luminance() - threshold;
        const float value = softness > 0.0f ? Saturate(distance / softness + 0.5f)
                                            : (distance >= 0.0f ? 1.0f : 0.0f);
        return GrayColor(value);
    });
}

Result<void> RunSplitChannels(const TextureNodeCall& call, TextureNodeResults results) noexcept {
    const TexturePixelReader image(*call.images[0]);
    float LinearColor::* const channels[MaxTextureNodeOutputs] = {&LinearColor::r, &LinearColor::g,
                                                                  &LinearColor::b, &LinearColor::a};
    for (usize at = 0; at < MaxTextureNodeOutputs; ++at) {
        float LinearColor::* const channel = channels[at];
        if (auto shaded = ShadeTextureInputs(
                call, results[at],
                [&](uint32 x, uint32 y) noexcept { return GrayColor(image.At(x, y).*channel); });
            !shaded) {
            return shaded;
        }
    }

    return Result<void>::Success();
}

Result<void> RunCombineChannels(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader red(*call.images[0]);
    const TexturePixelReader green(*call.images[1]);
    const TexturePixelReader blue(*call.images[2]);
    const TexturePixelReader alpha(*call.images[3]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        return LinearColor(red.At(x, y).r, green.At(x, y).r, blue.At(x, y).r, alpha.At(x, y).r);
    });
}

// 아래 색 base 위에 top을 mode로 얹은 값이다.
float BlendChannel(TextureBlendMode mode, float base, float top) noexcept {
    switch (mode) {
    case TextureBlendMode::Add:
        return base + top;
    case TextureBlendMode::Subtract:
        return base - top;
    case TextureBlendMode::Multiply:
        return base * top;
    case TextureBlendMode::Screen:
        return 1.0f - (1.0f - base) * (1.0f - top);
    case TextureBlendMode::Overlay:
        return base < 0.5f ? 2.0f * base * top : 1.0f - 2.0f * (1.0f - base) * (1.0f - top);
    case TextureBlendMode::SoftLight:
        return (1.0f - 2.0f * top) * base * base + 2.0f * top * base;
    case TextureBlendMode::Darken:
        return math::Min(base, top);
    case TextureBlendMode::Lighten:
        return math::Max(base, top);
    case TextureBlendMode::Difference:
        return math::Abs(base - top);
    case TextureBlendMode::Divide:
        return top != 0.0f ? base / top : 0.0f;
    case TextureBlendMode::Step:
        return base >= top ? 1.0f : 0.0f;
    default:
        return top;
    }
}

} // namespace

Result<void> RunTextureColorNode(const TextureNodeCall& call, TextureNodeResults results) noexcept {
    TextureImage& out = results[0];
    switch (call.op) {
    case TextureNodeOp::Add:
        return CombineInputs(call, out, [](float a, float b) noexcept { return a + b; });
    case TextureNodeOp::Subtract:
        return CombineInputs(call, out, [](float a, float b) noexcept { return a - b; });
    case TextureNodeOp::Multiply:
        return CombineInputs(call, out, [](float a, float b) noexcept { return a * b; });
    case TextureNodeOp::Divide:
        return CombineInputs(call, out,
                             [](float a, float b) noexcept { return b != 0.0f ? a / b : 0.0f; });
    case TextureNodeOp::Minimum:
        return CombineInputs(call, out, [](float a, float b) noexcept { return math::Min(a, b); });
    case TextureNodeOp::Maximum:
        return CombineInputs(call, out, [](float a, float b) noexcept { return math::Max(a, b); });
    case TextureNodeOp::Power:
        return CombineInputs(call, out, &PowerOf);
    case TextureNodeOp::Lerp:
        return RunLerp(call, out);
    case TextureNodeOp::BrightnessContrast: {
        const float brightness = call.Float(1);
        const float contrast = call.Float(2);
        return AdjustInput(call, out, [&](float value) noexcept {
            return (value - 0.5f) * contrast + 0.5f + brightness;
        });
    }
    case TextureNodeOp::HueSaturation:
        return RunHueSaturation(call, out);
    case TextureNodeOp::Levels:
        return RunLevels(call, out);
    case TextureNodeOp::Invert:
        return AdjustInput(call, out, [](float value) noexcept { return 1.0f - value; });
    case TextureNodeOp::Grayscale: {
        const TexturePixelReader image(*call.images[0]);
        return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
            const LinearColor& color = image.At(x, y);
            return GrayColor(color.Luminance()).WithAlpha(color.a);
        });
    }
    case TextureNodeOp::Threshold:
        return RunThreshold(call, out);
    case TextureNodeOp::SplitChannels:
        return RunSplitChannels(call, results);
    case TextureNodeOp::CombineChannels:
        return RunCombineChannels(call, out);
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

Result<void> RunTextureBlendNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader background(*call.images[0]);
    const TexturePixelReader foreground(*call.images[1]);
    const TexturePixelReader mask(*call.images[2]);
    const auto mode = call.Choice<TextureBlendMode>(3);
    const float opacity = Saturate(call.Float(4));
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& base = background.At(x, y);
        const LinearColor& top = foreground.At(x, y);
        const float weight = Saturate(mask.At(x, y).r) * Saturate(top.a) * opacity;
        return LinearColor(math::Lerp(base.r, BlendChannel(mode, base.r, top.r), weight),
                           math::Lerp(base.g, BlendChannel(mode, base.g, top.g), weight),
                           math::Lerp(base.b, BlendChannel(mode, base.b, top.b), weight),
                           base.a + (1.0f - base.a) * weight);
    });
}

} // namespace rocks::texturegraph
