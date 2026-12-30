#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.h>

#include <Cloth/ClothSolverFrame.h>

#include "ClothCcdHit.h"
#include "ClothSolverCloth.h"

// ClothSolver의 입자·천 목록이다(Docs/Design/ClothSimulation 9.2.1절 — UE PBDEvolution 입자와
// FClothingSimulationSolver 배열). 모든 천 LOD의 입자를 한 배열에 구간으로 모은다.
namespace rocks {

// solver delta의 처음 값이다(UE FClothingSimulationSolver DeltaTime = (FSolverReal)(1. / 30.) —
// ChaosClothingSimulationSolver.cpp:118, 187).
inline constexpr float ClothInitialDeltaTime = static_cast<float>(1.0 / 30.0);

struct ClothSolverState {
    explicit ClothSolverState(Allocator& allocator) noexcept
        : x(allocator), v(allocator), p(allocator), m(allocator), invM(allocator),
          animPositions(allocator), oldAnimPositions(allocator),
          interpolatedAnimPositions(allocator), animNormals(allocator), oldAnimNormals(allocator),
          interpolatedAnimNormals(allocator), animVelocities(allocator), normals(allocator),
          cloths(allocator), ccdHits(allocator), externalShapes(allocator),
          externalConvexes(allocator), externalBuildShapes(allocator),
          externalBuildConvexes(allocator) {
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
    // CCD convex 평면 교차 후보 작업 배열이다(11.6.7절). AddCloth가 천들의 convex 평면 수 최댓값
    // 이상으로 용량을 잡아 단계 안에서는 할당하지 않는다.
    Array<cloth_solver::ClothCcdHit> ccdHits;
    // 외부 형상 목록과 convex 자료다(11.7.2절 — 모든 천이 같이 쓴다). Update 자리마다 frame 외부
    // 목록으로 작업 배열(externalBuild…)에 만든 뒤 맞바꾼다(실패해도 지금 목록이 그대로다).
    Array<ClothCollisionShape> externalShapes;
    Array<cloth_convex::ClothConvexFaces> externalConvexes;
    Array<ClothCollisionShape> externalBuildShapes;
    Array<cloth_convex::ClothConvexFaces> externalBuildConvexes;
    // solver 공간의 월드 원점 L·길이 배율 s다(9.8.1절). 천이 하나라도 있을 때만 뜻이 있다(첫
    // AddCloth가 정한다).
    Vec3d solverOrigin{0.0, 0.0, 0.0};
    double solverScale = 1.0;
    // 지난 Update 자리 끝의 원점이다(UE OldLocalSpaceLocation — 10.2.2절).
    Vec3d oldSolverOrigin{0.0, 0.0, 0.0};
    // 컴포넌트 공간 관성 비율에 쓰는 컴포넌트 회전이다(UE LocalSpaceRotation — 첫 AddCloth와 delta
    // > 0 Step에서만 frame componentToWorld 회전으로 바꾼다. delta 0 Update 자리는 이 값을 쓴다).
    Quatd componentRotation = Quatd::Identity();
    // 마지막 Update 자리의 delta(smoothing 뒤 — UE DeltaTime)와 관성 비율(UE VelocityScale)이다.
    float deltaTime = ClothInitialDeltaTime;
    double velocityScale = 1.0;
    // 이번 진행 Step의 solver 바람(cm/s — frame windVelocity × 100f), 점 기반 바람 적응 값, 점 기반
    // 바람 천의 공기역학 끔 표지다(12.2.1절). delta > 0 Step만 바꾼다.
    Vec3 windVelocity{0.0f, 0.0f, 0.0f};
    float windAdaptation = ClothDefaultWindAdaptation;
    bool pointBasedWindDisablesAerodynamics = true;
    // 이번 진행 Step의 엉킴 풀기 최대 이동이다(12.5.1절 — frame 값). delta > 0 Step만 바꾼다.
    float triangleIntersectionMaxDelta = ClothDefaultTriangleIntersectionMaxDelta;
    // 충돌 substep 보간의 float 누적 시간이다(UE FPBDEvolution::MTime과 solver Time — 11.3.1절).
    // substep마다 evolutionTime에 substep delta를 더하고, 진행 Step 끝에 time = evolutionTime이다.
    // 되돌리지 않는다.
    float evolutionTime = 0.0f;
    float time = 0.0f;
    // delta > 0 Step을 한 번이라도 마쳤는가다(UE PrevSimulationTime ≠ 0 — 아니면 문맥 reset).
    bool simulated = false;
    // 실행 중 반복 설정이다(13.6.2절 — 첫 AddCloth가 그 천의 공유 설정으로 정하고 interactor가
    // 바꾼다. useLocalSpaceSimulation은 읽지 않는다).
    ClothSharedConfig sharedConfig;
    // 마지막으로 진행한 Step의 반복·substep 수다(진행하지 않았으면 0).
    uint32 lastIterationCount = 0;
    uint32 lastSubstepCount = 0;
};

} // namespace rocks
