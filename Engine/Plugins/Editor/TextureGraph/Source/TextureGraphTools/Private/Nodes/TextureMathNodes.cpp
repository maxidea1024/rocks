#include "TextureNodeKernels.h"
#include "TextureNodeSettings.h"
#include "TexturePixels.h"

#include <TextureGraphTools/TextureNodeOptions.h>

// 함수 하나를 화소마다 쓰는 수식 노드와 색 고르기다(Docs/Design/TextureGraph.ko.md 5.3절–5.4절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

constexpr float DegreesPerTurn = 360.0f;
constexpr uint32 MaxMaterialIdColors = 4;

float CubeRootOf(float value) noexcept {
    const float root = PlatformMath::Pow(math::Abs(value), 1.0f / 3.0f);
    return value < 0.0f ? -root : root;
}

float LogarithmOf(float value) noexcept {
    return value > 0.0f ? PlatformMath::Log(value) : 0.0f;
}

float TrigonometryOf(TextureTrigonometryKind kind, float value) noexcept {
    switch (kind) {
    case TextureTrigonometryKind::Cosine:
        return PlatformMath::Cos(value);
    case TextureTrigonometryKind::Tangent: {
        const float cosine = PlatformMath::Cos(value);
        return cosine != 0.0f ? PlatformMath::Sin(value) / cosine : 0.0f;
    }
    case TextureTrigonometryKind::ArcSine:
    case TextureTrigonometryKind::ArcCosine: {
        const float unit = math::Clamp(value, -1.0f, 1.0f);
        const float sine = PlatformMath::Atan2(unit, PlatformMath::Sqrt(1.0f - unit * unit));
        return kind == TextureTrigonometryKind::ArcSine ? sine : math::HalfPi<float> - sine;
    }
    case TextureTrigonometryKind::ArcTangent:
        return PlatformMath::Atan2(value, 1.0f);
    default:
        return PlatformMath::Sin(value);
    }
}

bool Compares(TextureCompareKind kind, float a, float b) noexcept {
    switch (kind) {
    case TextureCompareKind::GreaterOrEqual:
        return a >= b;
    case TextureCompareKind::Less:
        return a < b;
    case TextureCompareKind::LessOrEqual:
        return a <= b;
    case TextureCompareKind::Equal:
        return a == b;
    case TextureCompareKind::NotEqual:
        return a != b;
    default:
        return a > b;
    }
}

// 빨강, 초록, 파랑마다 apply한 색이다. 알파는 그대로다.
template <typename Apply>
Result<void> ApplyToChannels(const TextureNodeCall& call, TextureImage& out,
                             Apply&& apply) noexcept {
    const TexturePixelReader image(*call.images[0]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        return LinearColor(apply(color.r), apply(color.g), apply(color.b), color.a);
    });
}

Result<void> RunMultiplyAdd(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader a(*call.images[0]);
    const TexturePixelReader b(*call.images[1]);
    const TexturePixelReader c(*call.images[2]);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& left = a.At(x, y);
        const LinearColor& right = b.At(x, y);
        const LinearColor& added = c.At(x, y);
        return LinearColor(left.r * right.r + added.r, left.g * right.g + added.g,
                           left.b * right.b + added.b, left.a);
    });
}

Result<void> RunProduct(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader a(*call.images[0]);
    const TexturePixelReader b(*call.images[1]);
    const bool cross = call.op == TextureNodeOp::Cross;
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& left = a.At(x, y);
        const LinearColor& right = b.At(x, y);
        return cross ? LinearColor(left.g * right.b - left.b * right.g,
                                   left.b * right.r - left.r * right.b,
                                   left.r * right.g - left.g * right.r, left.a)
                     : GrayColor(left.r * right.r + left.g * right.g + left.b * right.b);
    });
}

Result<void> RunIfThenElse(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader a(*call.images[0]);
    const TexturePixelReader b(*call.images[1]);
    const TexturePixelReader passed(*call.images[2]);
    const TexturePixelReader failed(*call.images[3]);
    const auto kind = call.Choice<TextureCompareKind>(4);
    const bool whole = call.Choice<TextureCompareChannels>(5) == TextureCompareChannels::Luminance;
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& left = a.At(x, y);
        const LinearColor& right = b.At(x, y);
        const LinearColor& yes = passed.At(x, y);
        const LinearColor& no = failed.At(x, y);
        if (whole) {
            return Compares(kind, left.Luminance(), right.Luminance()) ? yes : no;
        }

        return LinearColor(Compares(kind, left.r, right.r) ? yes.r : no.r,
                           Compares(kind, left.g, right.g) ? yes.g : no.g,
                           Compares(kind, left.b, right.b) ? yes.b : no.b, yes.a);
    });
}

Result<void> RunSmoothStep(const TextureNodeCall& call, TextureImage& out) noexcept {
    const float start = call.Float(1);
    const float range = call.Float(2) - start;
    return ApplyToChannels(call, out, [&](float value) noexcept {
        // 범위가 없으면 그 값에서 갈리는 두 값이다.
        const float t =
            range != 0.0f ? Saturate((value - start) / range) : (value >= start ? 1.0f : 0.0f);
        return t * t * (3.0f - 2.0f * t);
    });
}

Result<void> RunHsv(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const bool toHsv = call.op == TextureNodeOp::RgbToHsv;
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        if (toHsv) {
            LinearColor hsv = color.LinearRGBToHSV();
            hsv.r = WrapUnit(hsv.r / DegreesPerTurn);
            return hsv;
        }

        return LinearColor(WrapUnit(color.r) * DegreesPerTurn, color.g, color.b, color.a)
            .HSVToLinearRGB();
    });
}

Result<void> RunMaterialId(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader image(*call.images[0]);
    const uint32 count = math::Min(call.Count(1), MaxMaterialIdColors);
    LinearColor colors[MaxMaterialIdColors];
    for (uint32 at = 0; at < count; ++at) {
        colors[at] = call.Color(2 + at);
    }

    const float tolerance = math::Max(call.Float(6), 0.0f);
    return ShadeTextureInputs(call, out, [&](uint32 x, uint32 y) noexcept {
        const LinearColor& color = image.At(x, y);
        for (uint32 at = 0; at < count; ++at) {
            const float dr = color.r - colors[at].r;
            const float dg = color.g - colors[at].g;
            const float db = color.b - colors[at].b;
            if (dr * dr + dg * dg + db * db <= tolerance * tolerance) {
                return GrayColor(1.0f);
            }
        }

        return GrayColor(0.0f);
    });
}

} // namespace

Result<void> RunTextureMathNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    switch (call.op) {
    case TextureNodeOp::MultiplyAdd:
        return RunMultiplyAdd(call, out);
    case TextureNodeOp::Dot:
    case TextureNodeOp::Cross:
        return RunProduct(call, out);
    case TextureNodeOp::IfThenElse:
        return RunIfThenElse(call, out);
    case TextureNodeOp::Absolute:
        return ApplyToChannels(call, out, [](float value) noexcept { return math::Abs(value); });
    case TextureNodeOp::Ceil:
        return ApplyToChannels(call, out,
                               [](float value) noexcept { return PlatformMath::Ceil(value); });
    case TextureNodeOp::Floor:
        return ApplyToChannels(call, out,
                               [](float value) noexcept { return PlatformMath::Floor(value); });
    case TextureNodeOp::Round:
        return ApplyToChannels(
            call, out, [](float value) noexcept { return PlatformMath::Floor(value + 0.5f); });
    case TextureNodeOp::Square:
        return ApplyToChannels(call, out, [](float value) noexcept { return value * value; });
    case TextureNodeOp::Cube:
        return ApplyToChannels(call, out,
                               [](float value) noexcept { return value * value * value; });
    case TextureNodeOp::SquareRoot:
        return ApplyToChannels(call, out, [](float value) noexcept {
            return value > 0.0f ? PlatformMath::Sqrt(value) : 0.0f;
        });
    case TextureNodeOp::CubeRoot:
        return ApplyToChannels(call, out, &CubeRootOf);
    case TextureNodeOp::Exponential:
        return ApplyToChannels(call, out, [](float value) noexcept {
            return PlatformMath::Exp(math::Min(value, MaxTextureExponent));
        });
    case TextureNodeOp::Logarithm:
        return ApplyToChannels(call, out, &LogarithmOf);
    case TextureNodeOp::Logarithm2:
        return ApplyToChannels(
            call, out, [](float value) noexcept { return LogarithmOf(value) * NaturalToBase2; });
    case TextureNodeOp::Logarithm10:
        return ApplyToChannels(
            call, out, [](float value) noexcept { return LogarithmOf(value) * NaturalToBase10; });
    case TextureNodeOp::Clamp: {
        const float lowest = call.Float(1);
        const float highest = math::Max(call.Float(2), lowest);
        return ApplyToChannels(call, out, [&](float value) noexcept {
            return math::Min(math::Max(value, lowest), highest);
        });
    }
    case TextureNodeOp::SmoothStep:
        return RunSmoothStep(call, out);
    case TextureNodeOp::Trigonometry: {
        const auto kind = call.Choice<TextureTrigonometryKind>(1);
        return ApplyToChannels(
            call, out, [kind](float value) noexcept { return TrigonometryOf(kind, value); });
    }
    case TextureNodeOp::RgbToHsv:
    case TextureNodeOp::HsvToRgb:
        return RunHsv(call, out);
    case TextureNodeOp::MaterialId:
        return RunMaterialId(call, out);
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

} // namespace rocks::texturegraph
