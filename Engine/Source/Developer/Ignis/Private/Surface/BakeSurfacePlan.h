#pragma once

#include "../Material/BakeMaterialEvaluatorOptions.h"
#include "BakeSurfacePass.h"

#include <Core/Result.h>
#include <IgnisCore/Scene/BakeBlendMode.h>
#include <IgnisCore/Scene/BakeSurfaceChannelUse.h>

namespace rocks {

struct MaterialLightBakeSettings;

} // namespace rocks

namespace rocks::material {

class IrModule;
struct MaterialTraitsDesc;

} // namespace rocks::material

// 머티리얼 조합 하나의 표면 계획이다(Docs/Design/Ignis 14.9.5·14.9.9절): 어떤 채널을 어떤 크기로,
// 모듈의 어떤 결과에서 만드는지다. 평가 전에 조합마다 한 번 만들고 평가 작업들이 읽기만 한다.
namespace rocks::bake_surface {

// 재질 공간 둘(색, 세부)과 인스턴스 공간 하나다.
inline constexpr uint32 MaxBakeSurfacePasses = 3;

// 재질 공간 채널의 기본 한 변이다(UE BaseLightmass.ini [DevOptions.StaticLightingMaterial]).
inline constexpr uint32 BakeColorChannelBaseSize = 128;
inline constexpr uint32 BakeDetailChannelBaseSize = 256;

struct BakeSurfacePlan {
    BakeBlendMode blendMode = BakeBlendMode::Opaque;
    bool twoSided = false;
    bool castShadowAsMasked = false;
    float opacityClip = 0.0f;
    BakeSurfaceChannelUse channels;
    // channels 가운데 인스턴스 공간에서 평가하는 것이다(14.9.11절).
    BakeSurfaceChannelUse instanceChannels;
    // 채널에 곱하지 않고 표면(BakeMaterialSurface)에 옮겨 적는 배율이다(결정 IGD89).
    float diffuseBoost = 1.0f;
    float emissiveBoost = 1.0f;
    // ShadingModel 결과가 없을 때 표면 전체가 Unlit인지다.
    bool unlit = false;
    // 평가하지 않는 표면이다(Volume 도메인 — transmission 1, 나머지 0).
    bool constant = false;
    bake_material::BakeMaterialEvaluatorOptions options;
    BakeSurfacePass passes[MaxBakeSurfacePasses];
    uint32 passCount = 0;

    // 그 공간에서 평가하는 pass 수다.
    uint32 PassCountOf(bool isInstanced) const noexcept {
        uint32 count = 0;
        for (uint32 pass = 0; pass < passCount; ++pass) {
            count += passes[pass].isInstanced == isInstanced ? 1u : 0u;
        }

        return count;
    }
};

// 재질 공간 채널의 한 변이다: baseSize × scale을 2의 거듭제곱으로 올리고 [16, 2048]로 자른다.
//
// 예: BakeMaterialChannelSize(128, 1.0f) == 128, BakeMaterialChannelSize(128, 3.0f) == 512.
ROCKS_IGNIS_API uint32 BakeMaterialChannelSize(uint32 baseSize, float scale) noexcept;

// 조합의 계획을 만든다. traits는 그 번역의 유효 traits, settings는
// ResolveMaterialLightBakeSettings의 결과, instanceChannels는 ResolveBakeSurfaceSpaces의 결과다
// (blend mode가 쓰지 않는 채널은 무시한다). 인스턴스 공간 pass는 있으면 마지막 하나다. 오류: 결과
// 값의 번호나 형이 채널 규칙과 다르면 InvalidArgument다(IGN033 detail 3).
//
// 예:
//   auto plan = MakeBakeSurfacePlan(module, record.traits, record.settings,
//                                   record.instanceChannels);
//   for (uint32 pass = 0; pass < plan.Value().passCount; ++pass) { ... }
ROCKS_IGNIS_API Result<BakeSurfacePlan>
MakeBakeSurfacePlan(const material::IrModule& module, const material::MaterialTraitsDesc& traits,
                    const MaterialLightBakeSettings& settings,
                    const BakeSurfaceChannelUse& instanceChannels) noexcept;

// Volume 도메인 머티리얼의 계획이다: 빛이 그대로 지나가는 표면이다(렌더러는 볼륨 안개에만 그린다).
// 번역도 평가도 필요 없다.
ROCKS_IGNIS_API BakeSurfacePlan
MakeBakeVolumeSurfacePlan(const material::MaterialTraitsDesc& traits) noexcept;

} // namespace rocks::bake_surface
