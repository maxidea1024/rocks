#pragma once

#include <Base/Types.h>
#include <MaterialSchema/MaterialSurfaceEnums.h>

// 표면 저장 배치 결과다(Docs/Design/MaterialSystem 6.11절 LS-G3 — UE
// FSubstrateMaterialCompilationOutput의 종류·분류·closure 수·화소당 uint·기능·단순화 표지).
// 번역기가 예산 루프 끝에 채우고 MaterialShaderTraits::surface로 쿠킹 값에 실린다.
// 렌더(LayeredSurface LS2)가 타일 분류와 저장 크기에 쓴다.
//
// 사용 예(렌더):
//   if (traits.surface.complexity == SurfaceComplexity::Simple) { /* simple 타일 */ }
namespace rocks::material {

struct MaterialSurfaceLayout {
    SurfaceMaterialType materialType = SurfaceMaterialType::SingleSlab;
    SurfaceComplexity complexity = SurfaceComplexity::Simple;
    // 버려지지 않은 BSDF 수다(UE SubstrateClosureCount — 1 이상).
    uint8 closureCount = 1;
    // 화소당 uint 수다(UE SubstrateUintPerPixel — ⌈byte / 4⌉, 255에서 포화).
    uint8 uintPerPixel = 2;
    // 버려지지 않은 BSDF 기능 합이다(SurfaceFeature 비트).
    uint16 features = 0;
    // 예산을 넘어 단순화했는가다(UE bMaterialOutOfBudgetHasBeenSimplified).
    bool simplified = false;
    // closure 여럿으로 내보낸 표면을 표면 하나로 풀 때 나올 수 있는 셰이딩 모델 집합이다(1 <<
    // ShadingModel — LayeredSurface 8.9절). 0이면 표면 하나를 base pass가 바꾼다.
    uint32 layeredShadingModels = 0;
};

} // namespace rocks::material
