#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>

#include <Cloth/ClothTeleportMode.h>

// 천 solver 한 번 진행(또는 천 더하기)의 입력이다(Docs/Design/ClothSimulation 9.2.1절). 컴포넌트
// 연결(CX7)에서는 시뮬레이션 문맥이 채우고, 시험·도구는 직접 채운다.
//
// 사용 예:
//   ClothSolverFrame frame;
//   frame.deltaTime = 1.0f / 60.0f;
//   frame.boneMatrices = refToComponent.View();          // 메시 본마다 기준 pose → 컴포넌트
//   frame.boneTransforms = component.ComponentSpaceTransforms();
//   frame.componentToWorld = componentWorld;
//   frame.solverOrigin = componentWorld.translation;     // solver 공간 원점(월드)
//   solver.Step(frame);
//
// 수명: boneMatrices·boneTransforms가 가리키는 배열은 이 값을 넘긴 호출이 끝날 때까지만 살아
// 있으면 된다.
namespace rocks {

struct ClothCollisionData;

// 문맥 바람 적응 값의 기본이다(UE GetWindForCloth_GameThread의 바람 없는 갈래 — 12.2.1절).
inline constexpr float ClothDefaultWindAdaptation = 2.0f;
// 엉킴 풀기 한 번의 최대 이동 기본값이다(UE p.Chaos.TriangleIntersections.MaxDelta — 12.5.1절).
inline constexpr float ClothDefaultTriangleIntersectionMaxDelta = 0.01f;

struct ClothSolverFrame {
    // 진행 시간(초 — 문맥 delta)이다. solver가 smoothing한 값으로 진행한다(10.2.2절). 0이면
    // 진행하지 않는다(활성 LOD가 바뀐 천이 있을 때만 skin·reset한다 — 9.8.3절). 음수·비유한은
    // 오류다.
    float deltaTime = 0.0f;
    // 문맥 teleport 모드다(UE Context->TeleportMode — 10.2.1절). delta > 0 Step에서만 읽는다.
    ClothTeleportMode teleportMode = ClothTeleportMode::None;
    // 문맥 관성 비율이다(UE Context->VelocityScale). 유한하고 ≥ 0이어야 한다.
    float velocityScale = 1.0f;
    // solver delta smoothing을 쓰는가다(CVar physics.cloth.time_step_smoothing).
    bool timeStepSmoothing = true;
    // skin 대비 상대 속도 상한(cm/s)이다(CVar physics.cloth.max_velocity, 0 = 끔). 유한하고 ≥
    // 0이어야 한다.
    float maxRelativeVelocity = 0.0f;
    // 천 설정 기준 공간 자르기 값에 거는 전역 상한이다(10.3.1절 — CVar
    // physics.cloth.global_max_linear_velocity·globalMaxLinearAcceleration·globalMaxAngularVelocity·
    // globalMaxAngularAcceleration, UE p.ChaosCloth.MaxLinearVelocity 등). 0이면 끔이고 > 0이면 천
    // 설정이 꺼져 있어도 이 값으로 자른다. 선 값은 cm/s·cm/s², 각 값은 rad/s·rad/s²다. 유한하고
    // ≥ 0이어야 한다.
    float globalMaxLinearVelocity = 0.0f;
    float globalMaxLinearAcceleration = 0.0f;
    float globalMaxAngularVelocity = 0.0f;
    float globalMaxAngularAcceleration = 0.0f;
    // 메시 본마다 기준 pose → 컴포넌트 행렬이다(UE RefToLocals). 천의 usedBoneIndices가 이
    // 번호를 가리킨다.
    Span<const Mat4> boneMatrices;
    // 메시 본마다 컴포넌트 공간 transform이다(UE Context->BoneTransforms). 천의 기준 공간을 잡을
    // 때 referenceBoneIndex 칸만 읽는다(범위 밖이면 componentToWorld를 쓴다 — 9.8.3절). 읽는 칸은
    // IsValid여야 한다.
    Span<const Transform3f> boneTransforms;
    // 컴포넌트 → 월드다(UE Context->ComponentToWorld). IsValid(성분 유한 ∧ 회전 정규화)여야 한다.
    Transform componentToWorld;
    // solver 공간의 월드 원점 L과 길이 배율 s다(월드 = s × solver 위치 + L, 축은 월드 축 — UE
    // LocalSpaceLocation·LocalSpaceScale, 9.8.1절). 첫 AddCloth가 정하고 뒤 AddCloth는 지금
    // 값과 같아야 한다. delta > 0 Step이 원점을 옮기면 입자를 그만큼 옮겨 월드 위치를 지킨다
    // (10.2.5절). 배율은 solver 수명 동안 상수라 바뀌면 InvalidArgument다. delta 0 Step은 읽지
    // 않는다. 유한하고 solverScale > 1e-8f(UE UE_SMALL_NUMBER)여야 한다.
    Vec3d solverOrigin{0.0, 0.0, 0.0};
    double solverScale = 1.0;
    // solver 중력(cm/s², solver 공간)이다. interactor override면 그 값, 아니면 World 중력이다.
    Vec3 gravity{0.0f, 0.0f, ClothDefaultGravityZ};
    // 천 설정 useGravityOverride를 쓸 수 있는가다(interactor override 중이면 거짓).
    bool clothGravityOverrideAllowed = true;
    // 천 중력에 곱하는 값이다(CVar physics.cloth.gravity_multiplier).
    float gravityMultiplier = 1.0f;
    // 시간 의존 반복 수를 쓰는가다(CVar physics.cloth.disable_time_dependent_iterations의 반대).
    bool timeDependentIterations = true;
    // 메시 배율이다(UE MeshScale = (float)컴포넌트 world scale의 GetMax() × (1 / LocalSpaceScale),
    // 9.6.2절). tether 배율·최대 거리·backstop 반지름·거리에 곱한다. 유한하고 > 0이어야 한다(아니면
    // Step이 InvalidArgument). tether 배율에는 delta > 0인 첫 Step과 천 설정 tetherScale이 바뀐
    // Step의 값만 쓴다(UE와 같다).
    float meshScale = 1.0f;
    // 최대 거리 배율이다(UE 컴포넌트 ClothMaxDistanceScale). 0이면 천이 skin에 붙는다. 유한하고
    // ≥ 0이어야 한다.
    float maxDistanceScale = 1.0f;
    // 외부 충돌 형상이다(UE ExternalCollisionData — 11.7.1절). 충돌 원천·환경을 외부 충돌
    // 공간(scale을 뺀 컴포넌트 공간, cm)으로 모은 목록이고 컴포넌트의 모든 천이 같이 쓴다.
    // 구·연결·상자·convex만 읽고 usedBones·rootBoneScale·원소 bone은 읽지 않는다(외부 형상은 늘 뼈
    // 없음). null이면 없음이다. Update 자리 Step만 형상으로 넣고(그때마다 다시 넣는다), AddCloth는
    // 읽지 않는다. 연결 번호가 범위 밖·같은 구이거나 값이 비유한이거나 상자 회전이 단위가 아니면
    // Step이 InvalidArgument다. 가리키는 자료는 그 Step 호출이 끝날 때까지만 살아 있으면 된다.
    const ClothCollisionData* externalCollisions = nullptr;
    // 문맥 바람 속도(m/s, solver 축 = 월드 축)다(UE Context->WindVelocity를 float으로 좁힌 값 —
    // 12.2.1절). solver는 × 100f(cm/s)해 속도장 바람과 점 기반 바람에 쓴다. 회전·solverScale은 걸지
    // 않는다(UE와 같다). 장면 바람 원천이 없으면 0이다. 세 성분이 유한해야 한다(아니면 Step이
    // InvalidArgument). delta > 0 Step만 읽는다.
    Vec3 windVelocity{0.0f, 0.0f, 0.0f};
    // 점 기반 바람 적응 값이다(UE Context->WindAdaption — 바람이 없으면 2). 입자 법선과 바람 방향의
    // |내적|에 곱해 1로 자른다. 유한해야 한다(음수도 받는다). delta > 0 Step만 읽는다.
    float windAdaptation = ClothDefaultWindAdaptation;
    // 점 기반 바람 천(설정 usePointBasedWindModel)의 속도장 공기역학을 끄는가다(CVar
    // physics.cloth.legacy_disables_accurate_wind — UE p.ChaosCloth.LegacyDisablesAccurateWind,
    // 기본 참). 압력은 끄지 않는다.
    bool pointBasedWindDisablesAerodynamics = true;
    // 엉킴 풀기 한 번의 최대 이동(cm)이다(CVar physics.cloth.triangle_intersection_max_delta — UE
    // p.Chaos.TriangleIntersections.MaxDelta, 기본 0.01 — 12.5.1절). 윤곽 최소화 기울기 방향으로
    // 가장자리 꼭짓점을 밀고 면 꼭짓점을 당긴다. 유한해야 한다(음수도 받는다 — 아니면 Step이
    // InvalidArgument). delta > 0 Step만 읽는다.
    float triangleIntersectionMaxDelta = ClothDefaultTriangleIntersectionMaxDelta;
};

} // namespace rocks
