#pragma once

#include "../Material/BakeMaterialScan.h"

#include <Core/Optional.h>
#include <Core/Result.h>
#include <IgnisCore/Scene/BakeSurfaceChannelUse.h>

namespace rocks {

class Allocator;
struct MaterialLightBakeSettings;

} // namespace rocks

namespace rocks::bake_surface {

// 채널마다 정한 표면 공간이다(Docs/Design/Ignis 14.9.11절).
struct BakeSurfaceSpaces {
    // 인스턴스마다 다른 값(정점 색, world 위치, UV1 따위)을 읽는 채널이다. 나머지는 재질 공간이다.
    BakeSurfaceChannelUse instanceChannels;
    // instanceChannels가 처음 닿는 미분이다. 정점에서 평가하면 근사다(IGN021).
    Optional<bake_material::BakeScanSite> derivative;
};

// 번역 모듈에서 채널마다의 공간을 정한다. 채널을 만드는 값에 인스턴스마다 다른 값이 있으면 그
// 채널만 인스턴스 공간이다. 정점 색으로 색조만 바꾸는 잎은 albedo만 인스턴스 공간이고, 잎의 모양을
// 정하는 opacity는 텍스처 해상도로 남는다.
//
// 사용 예:
//   auto spaces = ResolveBakeSurfaceSpaces(allocator, module, traits, settings, table);
//   if (spaces && spaces.Value().instanceChannels.opacity) { /* 꼭짓점이나 격자에서 평가한다 */ }
//
// traits와 settings는 MakeBakeSurfacePlan과 같고, table은 표면 용도의 규칙이다. 오류: 결과 값의
// 번호나 형이 채널 규칙과 다름(InvalidArgument), 할당 실패.
Result<BakeSurfaceSpaces>
ResolveBakeSurfaceSpaces(Allocator& allocator, const material::IrModule& module,
                         const material::MaterialTraitsDesc& traits,
                         const MaterialLightBakeSettings& settings,
                         const bake_material::BakeContextTable& table) noexcept;

} // namespace rocks::bake_surface
