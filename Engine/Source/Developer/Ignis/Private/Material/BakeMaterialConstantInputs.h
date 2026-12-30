#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialParameterInfo.h>

namespace rocks::material {

struct MaterialArtifact;

} // namespace rocks::material

// 상수 블록 평가의 입력이다(Docs/Design/Ignis 14.9.3절 "상수 블록"). 모두 빌린다.
namespace rocks::bake_material {

// 굽기가 쓰는 subsurface profile 행이다(결정 IGD53 — 렌더러 render::DefaultSubsurfaceProfileRow와
// 같은 값. Ignis는 렌더러 모듈에 기대지 않는다).
inline constexpr uint32 BakeSubsurfaceProfileRow = 0;

struct BakeMaterialConstantInputs {
    // MakeBakeMaterialConstants가 만든 상수 부분이다(BakeMaterialValues::program).
    const material::MaterialArtifact* program = nullptr;
    // 인스턴스 override를 덮은 파라미터 표다(BakeMaterialValues::parameters).
    Span<const material::MaterialParameterInfo> parameters;
    // 번역 텍스처 slot마다의 크기다(slot 수와 같다). sizedTextures 밖 slot은 {0, 0, 0}이어도 된다.
    Span<const material::MaterialTextureExtent> textures;
    // 굽는 결과가 크기를 읽는 slot이다(BakeMaterialScan::sizedTextures). 크기가 0이면 오류다.
    Span<const uint32> sizedTextures;
    // 모든 SubsurfaceProfile 연산의 행이다(0–255).
    uint32 profileRow = BakeSubsurfaceProfileRow;
};

} // namespace rocks::bake_material
