#include "BakeMaterialContextValues.h"

#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialContextValue.h>

namespace rocks::bake_material_context {

namespace {

using bake_material::BakeContextRule;
using bake_material::BakeMaterialStatus;
using material::MaterialContextFeature;

constexpr BakeContextRule ExactRule{BakeMaterialStatus::Exact, false};
constexpr BakeContextRule ExactInstanceRule{BakeMaterialStatus::Exact, true};
constexpr BakeContextRule ApproximateRule{BakeMaterialStatus::Approximate, false};
constexpr BakeContextRule UnsupportedRule{BakeMaterialStatus::Unsupported, false};

bool IsOneOf(StringView name, Span<const StringView> names) noexcept {
    for (const StringView candidate : names) {
        if (name == candidate) {
            return true;
        }
    }

    return false;
}

// Vertex 묶음: 표본점 기하 값(정확·인스턴스). 채널 0 TexCoord·TwoSidedSign·PixelNormal만 인스턴스
// 값이 아니다(TexCoord 채널은 훑기가 본다. PixelNormal은 Normal 결과 — 공간은 Normal 진입점 훑기가
// 정한다, 14.9.3절 개정 36).
BakeContextRule VertexRule(StringView name) noexcept {
    const StringView material[] = {"TexCoord", "TwoSidedSign", "PixelNormal"};
    return IsOneOf(name, material) ? ExactRule : ExactInstanceRule;
}

// Primitive 묶음: 정확·인스턴스. DistanceCullFade는 근사 1, PerInstance*는 비instance Static 메시
// 상수라 인스턴스 값이 아니다.
BakeContextRule PrimitiveRule(StringView name) noexcept {
    if (name == StringView("DistanceCullFade")) {
        return ApproximateRule;
    }

    return name.StartsWith("PerInstance", StringComparison::CaseSensitive) ? ExactRule
                                                                           : ExactInstanceRule;
}

// Lightmap 묶음: LightmapUvs는 표본점 라이트맵 UV(정확·인스턴스), PrecomputedAoMask는 0(근사).
BakeContextRule LightmapRule(StringView name) noexcept {
    return name == StringView("LightmapUvs") ? ExactInstanceRule : ApproximateRule;
}

// View 묶음(굽기 view): 패스 표지·렌더 경로·capability·텍스처 mip 값은 정확, 나머지는 UE 내보내기
// 상수·캔버스 값(근사). 시점 값은 인스턴스 값이 아니다.
BakeContextRule ViewRule(StringView name) noexcept {
    const StringView exact[] = {"LightBakePass",
                                "GlobalIlluminationPass",
                                "RayTracingPass",
                                "ReflectionCapturePass",
                                "ShadowPass",
                                "VirtualizedGeometryPass",
                                "RenderPathDeferred",
                                "RenderPathForwardPlus",
                                "CapabilityTierSm5",
                                "CapabilityTierSm6",
                                "MaterialTextureMipBias",
                                "MaterialTextureDerivativeMultiply"};
    return IsOneOf(name, exact) ? ExactRule : ApproximateRule;
}

// PathTracing 묶음: 버퍼 둘은 미지원, 패스 표지 다섯은 거짓(정확).
BakeContextRule PathTracingRule(StringView name) noexcept {
    const StringView buffers[] = {"PathTracingBufferDefaultUv", "PathTracingBufferTextureLookup"};
    return IsOneOf(name, buffers) ? UnsupportedRule : ExactRule;
}

BakeContextRule FeatureRule(const material::MaterialContextValue& value) noexcept {
    switch (value.feature) {
    case MaterialContextFeature::Vertex:
        return VertexRule(value.name);
    case MaterialContextFeature::Primitive:
        return PrimitiveRule(value.name);
    case MaterialContextFeature::Lightmap:
        return LightmapRule(value.name);
    case MaterialContextFeature::Skin:
        return ExactInstanceRule;
    case MaterialContextFeature::View:
        return ViewRule(value.name);
    case MaterialContextFeature::PathTracing:
        return PathTracingRule(value.name);
    case MaterialContextFeature::Light:
    case MaterialContextFeature::Particle:
    case MaterialContextFeature::Decal:
    case MaterialContextFeature::PostProcess:
    case MaterialContextFeature::Sky:
    case MaterialContextFeature::Volume:
        return ApproximateRule;
    case MaterialContextFeature::Hair:
    case MaterialContextFeature::SpeedTree:
    case MaterialContextFeature::UserInterface:
    case MaterialContextFeature::Xr:
    case MaterialContextFeature::FirstPerson:
    case MaterialContextFeature::MeshPaint:
        return ExactRule;
    case MaterialContextFeature::Scene:
    case MaterialContextFeature::DistanceField:
    case MaterialContextFeature::RuntimeVirtualTexture:
    case MaterialContextFeature::Neural:
    case MaterialContextFeature::PhysicsField:
    case MaterialContextFeature::Water:
        return UnsupportedRule;
    }

    return BakeContextRule{BakeMaterialStatus::Contract, false};
}

// 문맥 값 테이블에서 이름의 번호다. 없으면 uint32 최댓값이다.
uint32 IndexOf(StringView name) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name == name) {
            return static_cast<uint32>(index);
        }
    }

    return NumericLimits<uint32>::Max();
}

} // namespace

} // namespace rocks::bake_material_context

namespace rocks::bake_material {

BakeContextRule ContextRule(uint32 index) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    if (index >= values.Size()) {
        return BakeContextRule{BakeMaterialStatus::Contract, false};
    }

    return bake_material_context::FeatureRule(values[index]);
}

uint32 TexCoordContextIndex() noexcept {
    return bake_material_context::IndexOf("TexCoord");
}

uint32 PixelNormalContextIndex() noexcept {
    return bake_material_context::IndexOf("PixelNormal");
}

uint32 TwoSidedSignContextIndex() noexcept {
    return bake_material_context::IndexOf("TwoSidedSign");
}

} // namespace rocks::bake_material
