#include <Renderer/GBufferEncoding.h>

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/ShadingModelDefinitions.h>

#include "HlslMathReference.h"

// GBuffer 인코딩·해독의 CPU 쪽이다(Docs/Design/Renderer 25.3절 — 셰이더 GBufferEncoding.rsh와 같은
// 식).
namespace rocks::render {

namespace {

constexpr float GBufferByteMax = 255.0f;
constexpr uint32 GBufferGreenShift = 10;
constexpr uint32 GBufferBlueShift = 20;
constexpr uint32 GBufferAlphaShift = 30;
// Toon 패턴 묶음(셰이더 Shading/ToonSurface.rsh PackToonPattern)의 UV bit 수와 자리다.
constexpr uint32 ToonPatternUvMax = 0xFFF;
constexpr uint32 ToonPatternVShift = 12;
constexpr uint32 ToonPatternProfileShift = 24;
// 간접 조도의 로그 부호화 상수(셰이더 Deferred/GBufferOcclusion.rsh와 같다)다.
constexpr float GBufferIrradianceLogBlackPoint = 0.00390625f;
constexpr float GBufferIrradianceLogRange = 16.0f;
constexpr float GBufferIrradianceLogBias = 0.5f;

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

uint8 QuantizeByte(float value) noexcept {
    return static_cast<uint8>(QuantizeUnorm(value, 255));
}

// UE EncodeSubsurfaceColor(√saturate)다. 음수·NaN은 0이다.
float EncodeSubsurfaceChannel(float value) noexcept {
    if (!(value > 0.0f)) {
        return 0.0f;
    }

    return static_cast<float>(
        platform::PlatformMath::Sqrt(static_cast<double>(value >= 1.0f ? 1.0f : value)));
}

// ClearCoat 아래 법선 인코딩 배율·중심(UE 0.25·128/255)과 해독 배율·중심(UE 4·512/255)이다(셰이더
// ClearCoatBottomNormal.rsh와 같다).
constexpr float ClearCoatBottomNormalEncodeScale = 0.25f;
constexpr float ClearCoatBottomNormalEncodeBias = 128.0f / 255.0f;
constexpr float ClearCoatBottomNormalDecodeScale = 4.0f;
constexpr float ClearCoatBottomNormalDecodeBias = 512.0f / 255.0f;

// ClearCoat 바닥층 roughness 상한이다(셰이더 SurfaceShading.rsh ClearCoatMaxBottomRoughness, UE
// 254/255).
constexpr float ClearCoatMaxBottomRoughness = 254.0f / 255.0f;

static_assert(SubsurfaceProfileOpacityThreshold == SUBSURFACE_PROFILE_OPACITY_EPS,
              "the C++ profile opacity threshold must match the shader definition");

// 셰이더 UnitVectorEncoding.rsh 팔면체 사상과 같은 식이다.
struct Octahedral {
    float x = 0.0f;
    float y = 0.0f;
};

float SignNotZero(float value) noexcept {
    return value >= 0.0f ? 1.0f : -1.0f;
}

Octahedral OctahedralWrap(const Octahedral& p) noexcept {
    return {(1.0f - math::Abs(p.y)) * SignNotZero(p.x), (1.0f - math::Abs(p.x)) * SignNotZero(p.y)};
}

Octahedral EncodeOctahedral(const Vec3& n) noexcept {
    const float inverse = 1.0f / (math::Abs(n.x) + math::Abs(n.y) + math::Abs(n.z));
    const Octahedral p{n.x * inverse, n.y * inverse};
    return n.z >= 0.0f ? p : OctahedralWrap(p);
}

Vec3 DecodeOctahedral(const Octahedral& e) noexcept {
    Vec3 n(e.x, e.y, 1.0f - math::Abs(e.x) - math::Abs(e.y));
    if (n.z < 0.0f) {
        const Octahedral wrapped = OctahedralWrap({n.x, n.y});
        n.x = wrapped.x;
        n.y = wrapped.y;
    }

    return n.NormalizedOr(Vec3(0.0f, 0.0f, 0.0f));
}

void EncodeCustomData(const GBufferSurface& surface, bool clearCoatBottomNormal,
                      uint8 (&d)[4]) noexcept {
    const ShadingModel model = static_cast<ShadingModel>(surface.shadingModel);
    if (model == ShadingModel::Subsurface || model == ShadingModel::TwoSidedFoliage ||
        model == ShadingModel::Cloth) {
        d[0] = QuantizeByte(EncodeSubsurfaceChannel(surface.subsurfaceColor.x));
        d[1] = QuantizeByte(EncodeSubsurfaceChannel(surface.subsurfaceColor.y));
        d[2] = QuantizeByte(EncodeSubsurfaceChannel(surface.subsurfaceColor.z));
        d[3] = QuantizeByte(model == ShadingModel::Cloth ? surface.customData0 : surface.opacity);
    } else if (model == ShadingModel::SubsurfaceProfile) {
        // UE EncodeSubsurfaceProfile — (profile, 0, 0), a = opacity.
        d[0] = QuantizeByte(surface.subsurfaceProfile);
        d[3] = QuantizeByte(surface.opacity);
    } else if (model == ShadingModel::Hair) {
        // UE ShadingModelsMaterial.ush:132–137(32.11절 RS9c): xy = oct(법선) × 0.5 + 0.5, z =
        // Backlit, w = 0.
        const Octahedral code = EncodeOctahedral(surface.normal);
        d[0] = QuantizeByte(code.x * 0.5f + 0.5f);
        d[1] = QuantizeByte(code.y * 0.5f + 0.5f);
        d[2] = QuantizeByte(surface.customData0);
    } else if (model == ShadingModel::Eye) {
        // UE ShadingModelsMaterial.ush:148–196(IRIS_NORMAL 0 — 32.10절 RS9b5a): (profile,
        // IrisPlaneNormal 팔면체 코드, 1 − IrisMask).
        d[0] = QuantizeByte(surface.subsurfaceProfile);
        d[1] = QuantizeByte(surface.irisPlaneNormalCode.x);
        d[2] = QuantizeByte(surface.irisPlaneNormalCode.y);
        d[3] = QuantizeByte(1.0f - surface.customData0);
    } else if (model == ShadingModel::Toon) {
        const uint32 packed =
            QuantizeUnorm(surface.customData0, ToonPatternUvMax) |
            (QuantizeUnorm(surface.customData1, ToonPatternUvMax) << ToonPatternVShift) |
            (static_cast<uint32>(QuantizeByte(surface.subsurfaceProfile))
             << ToonPatternProfileShift);
        for (usize index = 0; index < 4; ++index) {
            d[index] = static_cast<uint8>((packed >> (index * 8)) & 0xFFu);
        }
    } else if (model == ShadingModel::ClearCoat) {
        d[0] = QuantizeByte(surface.customData0);
        d[1] = QuantizeByte(surface.customData1);
        // 아래 법선(z·a)은 설정이 켜졌을 때만이다(UE r.ClearCoatNormal 기본 0 — 0으로 둔다).
        if (clearCoatBottomNormal) {
            const ClearCoatBottomNormalCode code =
                EncodeClearCoatBottomNormal(surface.clearCoatBottomNormal, surface.normal);
            d[2] = QuantizeByte(code.z);
            d[3] = QuantizeByte(code.a);
        }
    }
}

void DecodeCustomData(const uint8 (&d)[4], bool clearCoatBottomNormal,
                      GBufferSurface& surface) noexcept {
    const ShadingModel model = static_cast<ShadingModel>(surface.shadingModel);
    const auto channel = [&d](usize index) noexcept {
        return static_cast<float>(d[index]) / GBufferByteMax;
    };
    if (model == ShadingModel::Subsurface || model == ShadingModel::TwoSidedFoliage ||
        model == ShadingModel::Cloth) {
        // UE ExtractSubsurfaceColor(제곱)다.
        surface.subsurfaceColor =
            Vec3(channel(0) * channel(0), channel(1) * channel(1), channel(2) * channel(2));
        if (model == ShadingModel::Cloth) {
            surface.customData0 = channel(3);
        } else {
            surface.opacity = channel(3);
        }
    } else if (model == ShadingModel::SubsurfaceProfile) {
        surface.subsurfaceProfile = channel(0);
        surface.opacity = channel(3);
    } else if (model == ShadingModel::Hair) {
        // Backlit만 되돌린다(셰이더와 같다 — 조명은 GBuffer A 법선).
        surface.customData0 = channel(2);
    } else if (model == ShadingModel::Eye) {
        // Eye 인코딩의 역이다: IrisMask = 1 − D.a, IrisDistance = 저장한 B r(셰이더
        // GBufferSurfaceAttributes와 같다).
        surface.subsurfaceProfile = channel(0);
        surface.irisPlaneNormalCode = Vec2(channel(1), channel(2));
        surface.customData0 = 1.0f - channel(3);
        surface.customData1 = surface.metallic;
        surface.opacity = channel(3);
    } else if (model == ShadingModel::Toon) {
        uint32 packed = 0;
        for (usize index = 0; index < 4; ++index) {
            packed |= static_cast<uint32>(d[index]) << (index * 8);
        }

        surface.customData0 = DequantizeUnorm(packed & ToonPatternUvMax, ToonPatternUvMax);
        surface.customData1 =
            DequantizeUnorm((packed >> ToonPatternVShift) & ToonPatternUvMax, ToonPatternUvMax);
        surface.subsurfaceProfile = channel(3);
    } else if (model == ShadingModel::ClearCoat) {
        surface.customData0 = channel(0);
        surface.customData1 = channel(1);
        if (clearCoatBottomNormal) {
            surface.clearCoatBottomNormal =
                DecodeClearCoatBottomNormal({channel(3), channel(2)}, surface.normal);
        }
    }
}

} // namespace

ClearCoatBottomNormalCode EncodeClearCoatBottomNormal(const Vec3& bottomNormal,
                                                      const Vec3& topNormal) noexcept {
    const Octahedral bottom = EncodeOctahedral(bottomNormal);
    const Octahedral top = EncodeOctahedral(topNormal);
    ClearCoatBottomNormalCode code;
    code.a =
        (bottom.x - top.x) * ClearCoatBottomNormalEncodeScale + ClearCoatBottomNormalEncodeBias;
    code.z =
        (bottom.y - top.y) * ClearCoatBottomNormalEncodeScale + ClearCoatBottomNormalEncodeBias;
    return code;
}

Vec3 DecodeClearCoatBottomNormal(const ClearCoatBottomNormalCode& code,
                                 const Vec3& topNormal) noexcept {
    const Octahedral top = EncodeOctahedral(topNormal);
    return DecodeOctahedral(
        {code.a * ClearCoatBottomNormalDecodeScale - ClearCoatBottomNormalDecodeBias + top.x,
         code.z * ClearCoatBottomNormalDecodeScale - ClearCoatBottomNormalDecodeBias + top.y});
}

bool ShadingModelUsesGBufferD(uint32 shadingModel) noexcept {
    return shadingModel < MaxShadingModelCount &&
           (GBufferCustomDataShadingModels & (1u << shadingModel)) != 0;
}

GBufferSurface ApplyShadingModelSurfaceRules(GBufferSurface surface) noexcept {
    const ShadingModel model = static_cast<ShadingModel>(surface.shadingModel);
    if (model == ShadingModel::ClearCoat) {
        surface.customData0 = detail::HlslSaturate(surface.customData0);
        surface.customData1 = detail::HlslSaturate(surface.customData1);
        surface.roughness = detail::HlslClamp(surface.roughness, 0.0f, ClearCoatMaxBottomRoughness);
    } else if (model == ShadingModel::Cloth) {
        surface.customData0 = detail::HlslSaturate(surface.customData0);
    } else if (model == ShadingModel::Hair) {
        // UE Backlit saturate(32.11절 RS9c).
        surface.customData0 = detail::HlslSaturate(surface.customData0);
    } else if (model == ShadingModel::Eye) {
        // UE IrisMask·IrisDistance saturate(32.10절 RS9b5a) — opacity 문턱 규칙은 없다.
        surface.customData0 = detail::HlslSaturate(surface.customData0);
        surface.customData1 = detail::HlslSaturate(surface.customData1);
    } else if (model == ShadingModel::Toon) {
        surface.customData0 = detail::HlslSaturate(surface.customData0);
        surface.customData1 = detail::HlslSaturate(surface.customData1);
        surface.subsurfaceProfile = detail::HlslSaturate(surface.subsurfaceProfile);
    }

    if (ShadingModelUsesGBufferD(surface.shadingModel)) {
        surface.subsurfaceColor = Vec3(detail::HlslSaturate(surface.subsurfaceColor.x),
                                       detail::HlslSaturate(surface.subsurfaceColor.y),
                                       detail::HlslSaturate(surface.subsurfaceColor.z));
        surface.opacity = detail::HlslSaturate(surface.opacity);
    }

    if (model == ShadingModel::SubsurfaceProfile) {
        surface.subsurfaceProfile = detail::HlslSaturate(surface.subsurfaceProfile);
        if (!(surface.opacity > SubsurfaceProfileOpacityThreshold)) {
            surface.shadingModel = static_cast<uint32>(ShadingModel::DefaultLit);
        }
    }

    return surface;
}

float EncodeGBufferIrradiance(float irradiance, float preExposure) noexcept {
    return static_cast<float>(platform::PlatformMath::Log2(
               static_cast<double>(irradiance * preExposure + GBufferIrradianceLogBlackPoint))) /
               GBufferIrradianceLogRange +
           GBufferIrradianceLogBias;
}

float DecodeGBufferIrradiance(float encoded, float preExposure) noexcept {
    const float logValue = (encoded - GBufferIrradianceLogBias) * GBufferIrradianceLogRange;
    const float value =
        static_cast<float>(platform::PlatformMath::Pow(2.0, static_cast<double>(logValue)));
    return math::Max(value - GBufferIrradianceLogBlackPoint, 0.0f) / preExposure;
}

GBufferTexels EncodeGBuffer(const GBufferSurface& surface,
                            const GBufferShaderSettings& settings) noexcept {
    const bool clearCoatBottomNormal = settings.clearCoatBottomNormal;
    const bool eye = surface.shadingModel == static_cast<uint32>(ShadingModel::Eye);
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

    // Eye는 B r에 IrisDistance를 쓴다(UE GBuffer.Metallic = IrisDistance — 32.10절 RS9b5a).
    // 홍채 법선 설정의 Eye는 B r·g에 caustic 법선 코드를 쓴다(32.10.4절 RS9b5b).
    const float storedMetallic = !eye                  ? surface.metallic
                                 : settings.irisNormal ? surface.irisCausticCode.x
                                                       : surface.customData1;
    const float storedSpecular =
        eye && settings.irisNormal ? surface.irisCausticCode.y : surface.specular;
    const Color material =
        LinearColor(storedMetallic, storedSpecular, surface.roughness, 0.0f).QuantizeRound();
    texels.b[0] = material.r;
    texels.b[1] = material.g;
    texels.b[2] = material.b;
    texels.b[3] =
        static_cast<uint8>(EncodeShadingModel(surface.shadingModel) |
                           (surface.staticLightingMarks & GBufferStaticLightingMarksMask));

    // sRGB 형식은 rgb를 sRGB로 인코딩하고 alpha는 선형이다(ToSRGB가 같은 규칙).
    const float occlusion =
        settings.bakedLighting
            ? EncodeGBufferIrradiance(surface.indirectIrradiance * surface.ambientOcclusion,
                                      settings.preExposure)
            : surface.ambientOcclusion;
    const Color color =
        LinearColor(surface.baseColor.x, surface.baseColor.y, surface.baseColor.z, occlusion)
            .ToSRGB();
    texels.c[0] = color.r;
    texels.c[1] = color.g;
    texels.c[2] = color.b;
    texels.c[3] = color.a;
    EncodeCustomData(surface, clearCoatBottomNormal, texels.d);
    return texels;
}

GBufferSurface DecodeGBuffer(const GBufferTexels& texels,
                             const GBufferShaderSettings& settings) noexcept {
    const bool clearCoatBottomNormal = settings.clearCoatBottomNormal;
    GBufferSurface surface;
    const Vec3 encoded(
        DequantizeUnorm(texels.a & GBufferNormalMax, GBufferNormalMax),
        DequantizeUnorm((texels.a >> GBufferGreenShift) & GBufferNormalMax, GBufferNormalMax),
        DequantizeUnorm((texels.a >> GBufferBlueShift) & GBufferNormalMax, GBufferNormalMax));
    surface.normal = (encoded * 2.0f - Vec3(1.0f, 1.0f, 1.0f)).NormalizedOr(Vec3(0.0f, 0.0f, 0.0f));
    surface.clearCoatBottomNormal = surface.normal;
    surface.perObjectData = DequantizeUnorm(texels.a >> GBufferAlphaShift, GBufferAlphaMax);
    surface.metallic = static_cast<float>(texels.b[0]) / GBufferByteMax;
    surface.specular = static_cast<float>(texels.b[1]) / GBufferByteMax;
    surface.roughness = static_cast<float>(texels.b[2]) / GBufferByteMax;
    surface.shadingModel = static_cast<uint32>(texels.b[3]) & GBufferShadingModelMask;
    surface.staticLightingMarks = texels.b[3] & GBufferStaticLightingMarksMask;
    const LinearColor color =
        LinearColor::FromSRGB(Color(texels.c[0], texels.c[1], texels.c[2], texels.c[3]));
    surface.baseColor = Vec3(color.r, color.g, color.b);
    surface.ambientOcclusion = settings.bakedLighting ? 1.0f : color.a;
    surface.indirectIrradiance =
        settings.bakedLighting ? DecodeGBufferIrradiance(color.a, settings.preExposure) : 1.0f;
    // D는 D 모델만 읽는다(UE HasCustomGBufferData ? D : 0 — 셰이더 DecodeGBuffer와 같다).
    if (ShadingModelUsesGBufferD(surface.shadingModel)) {
        DecodeCustomData(texels.d, clearCoatBottomNormal, surface);
        if (settings.irisNormal && surface.shadingModel == static_cast<uint32>(ShadingModel::Eye)) {
            // B r·g는 caustic 법선 코드, 조명 specular는 0.25다(32.10.4절 RS9b5b).
            surface.irisCausticCode = Vec2(surface.metallic, surface.specular);
            surface.specular = IrisNormalSpecular;
            surface.customData1 = 0.0f;
        }
    }

    return surface;
}

} // namespace rocks::render
