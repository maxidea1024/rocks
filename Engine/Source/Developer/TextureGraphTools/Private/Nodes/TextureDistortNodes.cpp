#include "TextureNodeKernels.h"
#include "TexturePixels.h"

#include <TextureGraphTools/TextureNodeOptions.h>

// 그림을 읽는 자리를 옮기는 노드다(Docs/Design/TextureGraph.ko.md 5.5절).
namespace rocks::texturegraph {

namespace {

using platform::PlatformMath;

Result<void> RunSlopeBlur(const TextureNodeCall& call, TextureImage& out) noexcept {
    // Intensity 1이 기울기 1에서 그림 폭만큼 가게 하는, 기울기를 재는 거리다.
    constexpr float MinReach = 0.004f;
    constexpr uint32 MaxSamples = 32;
    const TextureImage& image = *call.images[0];
    const TextureImage& slope = *call.images[1];
    const float aspect = static_cast<float>(call.width) / static_cast<float>(call.height);
    const float reachU = math::Max(MinReach, 1.0f / static_cast<float>(call.width));
    const float reachV = reachU * aspect;
    const uint32 samples = math::Min(call.Count(3), MaxSamples);
    const float step = call.Float(2) / static_cast<float>(samples);
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        LinearColor sum(0.0f, 0.0f, 0.0f, 0.0f);
        for (uint32 at = 0; at < samples; ++at) {
            const float dx = SampleTextureWrapped(slope, u + reachU, v).r -
                             SampleTextureWrapped(slope, u - reachU, v).r;
            const float dy = SampleTextureWrapped(slope, u, v + reachV).r -
                             SampleTextureWrapped(slope, u, v - reachV).r;
            // 경사의 방향으로만 가고 거리는 고르게 한다. 평평한 곳은 움직이지 않는다.
            const float length = PlatformMath::Sqrt(dx * dx + dy * dy);
            const float scale = step / math::Max(length, reachU * 2.0f);
            u -= dx * scale;
            v -= dy * scale * aspect;
            sum += SampleTextureWrapped(image, u, v);
        }

        return sum / static_cast<float>(samples);
    });
}

Result<void> RunDirectionalWarp(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TexturePixelReader amounts(*call.images[1]);
    const TextureImage& image = *call.images[0];
    const float angle = math::DegreesToRadians(call.Float(2));
    const float aspect = static_cast<float>(call.width) / static_cast<float>(call.height);
    const Vec2 direction(PlatformMath::Cos(angle) * call.Float(3),
                         PlatformMath::Sin(angle) * call.Float(3) * aspect);
    const float stepU = 1.0f / static_cast<float>(call.width);
    const float stepV = 1.0f / static_cast<float>(call.height);
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        const float amount = amounts.At(x, y).r;
        return SampleTextureWrapped(image,
                                    (static_cast<float>(x) + 0.5f) * stepU - direction.x * amount,
                                    (static_cast<float>(y) + 0.5f) * stepV - direction.y * amount);
    });
}

Result<void> RunSwirl(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    const Vec2 center = call.Vector(1);
    const float angle = math::DegreesToRadians(call.Float(2));
    const float radius = math::Max(call.Float(3), math::KindaSmallNumber<float>);
    // 정사각형이 아닌 그림에서도 원으로 돈다.
    const float aspect = static_cast<float>(call.height) / static_cast<float>(call.width);
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const float dx = u - center.x;
        const float dy = (v - center.y) * aspect;
        const float inside = Saturate(1.0f - PlatformMath::Sqrt(dx * dx + dy * dy) / radius);
        const float turn = angle * inside * inside;
        const float cosine = PlatformMath::Cos(turn);
        const float sine = PlatformMath::Sin(turn);
        return SampleTextureWrapped(image, center.x + dx * cosine - dy * sine,
                                    center.y + (dx * sine + dy * cosine) / aspect);
    });
}

Result<void> RunMirror(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    const auto axis = call.Choice<TextureMirrorAxis>(1);
    const bool horizontal = axis != TextureMirrorAxis::Vertical;
    const bool vertical = axis != TextureMirrorAxis::Horizontal;
    return ShadeTexture(call, out, [&](uint32 x, uint32 y) noexcept {
        return image.At(horizontal ? math::Min(x, call.width - 1 - x) : x,
                        vertical ? math::Min(y, call.height - 1 - y) : y);
    });
}

// 가장자리에는 반만큼 옮긴 그림을 쓴다. 옮긴 그림의 가장자리는 원래 그림의 안쪽이라 이어진다.
Result<void> RunMakeSeamless(const TextureNodeCall& call, TextureImage& out) noexcept {
    const TextureImage& image = *call.images[0];
    const float width = math::Max(call.Float(1), 1.0f / static_cast<float>(call.width));
    return ShadeTextureUv(call, out, [&](float u, float v) noexcept {
        const float edge = math::Min(math::Min(u, 1.0f - u), math::Min(v, 1.0f - v));
        const float t = Saturate(edge / width);
        const float weight = t * t * (3.0f - 2.0f * t);
        return SampleTextureWrapped(image, u, v) * weight +
               SampleTextureWrapped(image, u + 0.5f, v + 0.5f) * (1.0f - weight);
    });
}

} // namespace

Result<void> RunTextureDistortNode(const TextureNodeCall& call, TextureImage& out) noexcept {
    if (call.images[0]->IsConstant()) {
        return out.TrySetConstant(call.images[0]->At(0, 0));
    }

    switch (call.op) {
    case TextureNodeOp::SlopeBlur:
        return RunSlopeBlur(call, out);
    case TextureNodeOp::DirectionalWarp:
        return RunDirectionalWarp(call, out);
    case TextureNodeOp::Swirl:
        return RunSwirl(call, out);
    case TextureNodeOp::Mirror:
        return RunMirror(call, out);
    case TextureNodeOp::MakeSeamless:
        return RunMakeSeamless(call, out);
    default:
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
}

} // namespace rocks::texturegraph
