#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

#include "ClothSolverCloth.h"

// ClothSolver의 입자·천 목록이다(Docs/Design/ClothSimulation 9.2.1절 — UE PBDEvolution 입자와
// FClothingSimulationSolver 배열). 모든 천 LOD의 입자를 한 배열에 구간으로 모은다.
namespace rocks {

struct ClothSolverState {
    explicit ClothSolverState(Allocator& allocator) noexcept
        : x(allocator), v(allocator), p(allocator), m(allocator), invM(allocator),
          animPositions(allocator), oldAnimPositions(allocator),
          interpolatedAnimPositions(allocator), animNormals(allocator), oldAnimNormals(allocator),
          interpolatedAnimNormals(allocator), animVelocities(allocator), normals(allocator),
          cloths(allocator) {
    }

    // 입자: 위치·속도·예측 위치·질량·역질량(고정이면 0)이다.
    Array<Vec3> x;
    Array<Vec3> v;
    Array<Vec3> p;
    Array<float> m;
    Array<float> invM;
    // skin 쪽: 이번·지난 skin 위치와 substep 보간 위치, 같은 셋의 법선, skin 속도다.
    Array<Vec3> animPositions;
    Array<Vec3> oldAnimPositions;
    Array<Vec3> interpolatedAnimPositions;
    Array<Vec3> animNormals;
    Array<Vec3> oldAnimNormals;
    Array<Vec3> interpolatedAnimNormals;
    Array<Vec3> animVelocities;
    // 출력 법선이다(9.2.7절).
    Array<Vec3> normals;
    // 더한 순서의 천이다.
    Array<ClothSolverCloth> cloths;
    // solver 공간의 월드 원점 L·길이 배율 s다(9.8.1절). 천이 하나라도 있을 때만 뜻이 있다(첫
    // AddCloth가 정한다).
    Vec3d solverOrigin{0.0, 0.0, 0.0};
    double solverScale = 1.0;
    // 마지막으로 진행한 Step의 반복·substep 수다(진행하지 않았으면 0).
    uint32 lastIterationCount = 0;
    uint32 lastSubstepCount = 0;
};

} // namespace rocks
