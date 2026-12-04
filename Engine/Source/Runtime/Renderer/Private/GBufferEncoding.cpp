#include <Renderer/GBufferEncoding.h>

#include <Core/Math/Color.h>

// GBuffer 인코딩·해독의 CPU 쪽이다(Docs/Design/Renderer 25.3절 — 셰이더 GBufferEncoding.rsh와 같은
// 식).
namespace rocks::render {

namespace {

constexpr float GBufferByteMax = 255.0f;
constexpr uint32 GBufferGreenShift = 10;
constexpr uint32 GBufferBlueShift = 20;
constexpr uint32 GBufferAlphaShift = 30;

// [0, 1]로 자른 값을 max 단계의 가장 가까운 정수로 바꾼다(NaN·음수 0, 1 초과 max).
uint32 QuantizeUnorm(float value, uint32 max) noexcept {
    if (!(value > 0.0f)) {
        return 0;
    }

    if (value >= 1.0f) {
        return max;
    }

    return static_cast<uint32>(value * static_cast<float>(max) + 0.5f);
}

float DequantizeUnorm(uint32 value, uint32 max) noexcept {
    return static_cast<float>(value) / static_cast<float>(max);
}

uint8 EncodeShadingModel(uint32 shadingModel) noexcept {
    return static_cast<uint8>(shadingModel & GBufferShadingModelMask);
}

} // namespace

GBufferTexels EncodeGBuffer(const GBufferSurface& surface) noexcept {
    GBufferTexels texels;
    if (surface.shadingModel == static_cast<uint32>(ShadingModel::Unlit)) {
        // UE SetGBufferForUnlit — B.a = Unlit 번호(0), 나머지 0.
        texels.b[3] = EncodeShadingModel(surface.shadingModel);
        return texels;
    }

    const uint32 x = QuantizeUnorm(surface.normal.x * 0.5f + 0.5f, GBufferNormalMax);
    const uint32 y = QuantizeUnorm(surface.normal.y * 0.5f + 0.5f, GBufferNormalMax);
    const uint32 z = QuantizeUnorm(surface.normal.z * 0.5f + 0.5f, GBufferNormalMax);
    const uint32 w = QuantizeUnorm(surface.perObjectData, GBufferAlphaMax);
    texels.a = x | (y << GBufferGreenShift) | (z << GBufferBlueShift) | (w << GBufferAlphaShift);

    const Color material =
        LinearColor(surface.metallic, surface.specular, surface.roughness, 0.0f).QuantizeRound();
    texels.b[0] = material.r;
    texels.b[1] = material.g;
    texels.b[2] = material.b;
    texels.b[3] = EncodeShadingModel(surface.shadingModel);

    // sRGB 형식은 rgb를 sRGB로 인코딩하고 alpha는 선형이다(ToSRGB가 같은 규칙).
    const Color color = LinearColor(surface.baseColor.x, surface.baseColor.y, surface.baseColor.z,
                                    surface.ambientOcclusion)
                            .ToSRGB();
    texels.c[0] = color.r;
    texels.c[1] = color.g;
    texels.c[2] = color.b;
    texels.c[3] = color.a;
    return texels;
}

GBufferSurface DecodeGBuffer(const GBufferTexels& texels) noexcept {
    GBufferSurface surface;
    const Vec3 encoded(
        DequantizeUnorm(texels.a & GBufferNormalMax, GBufferNormalMax),
        DequantizeUnorm((texels.a >> GBufferGreenShift) & GBufferNormalMax, GBufferNormalMax),
        DequantizeUnorm((texels.a >> GBufferBlueShift) & GBufferNormalMax, GBufferNormalMax));
    surface.normal = (encoded * 2.0f - Vec3(1.0f, 1.0f, 1.0f)).NormalizedOr(Vec3(0.0f, 0.0f, 0.0f));
    surface.perObjectData = DequantizeUnorm(texels.a >> GBufferAlphaShift, GBufferAlphaMax);
    surface.metallic = static_cast<float>(texels.b[0]) / GBufferByteMax;
    surface.specular = static_cast<float>(texels.b[1]) / GBufferByteMax;
    surface.roughness = static_cast<float>(texels.b[2]) / GBufferByteMax;
    surface.shadingModel = static_cast<uint32>(texels.b[3]) & GBufferShadingModelMask;
    const LinearColor color =
        LinearColor::FromSRGB(Color(texels.c[0], texels.c[1], texels.c[2], texels.c[3]));
    surface.baseColor = Vec3(color.r, color.g, color.b);
    surface.ambientOcclusion = color.a;
    return surface;
}

} // namespace rocks::render
