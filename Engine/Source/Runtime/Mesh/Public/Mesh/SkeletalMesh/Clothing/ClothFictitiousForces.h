#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 지역 공간 천의 가상 힘(원심·Coriolis) 모형이다(Docs/Design/ClothSimulation 2.4절·3.5절, UE
// EChaosClothingSimulationSolverFictitiousForcesModel — CC/Public/ChaosCloth/
// ChaosClothingSimulationSolver.h:24–34, 값 순서가 같다).
namespace rocks {

ROCKS_ENUM()
enum class ClothFictitiousForces : uint8 {
    // 가상 힘을 주지 않는다.
    None,
    // 비율을 곱한 캐릭터 속도의 일부로 계산한다(UE 옛 동작).
    Legacy,
    // 자르기 뒤 실제로 준 속도로 계산한다.
    AppliedScale,
    // 비율을 곱하기 전 전체 캐릭터 속도로 계산한다(UE 기본).
    FullScale
};

} // namespace rocks
