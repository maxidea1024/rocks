#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>

// 천 solver 한 번 진행(또는 천 더하기)의 입력이다(Docs/Design/ClothSimulation 9.2.1절). 컴포넌트
// 연결(CX7)에서는 시뮬레이션 문맥이 채우고, 시험·도구는 직접 채운다.
//
// 사용 예:
//   ClothSolverFrame frame;
//   frame.deltaTime = 1.0f / 60.0f;
//   frame.boneMatrices = refToComponent.View();          // 메시 본마다 기준 pose → 컴포넌트
//   frame.componentToSolver = Transform3f::Identity();
//   solver.Step(frame);
//
// 수명: boneMatrices가 가리키는 배열은 이 값을 넘긴 호출이 끝날 때까지만 살아 있으면 된다.
namespace rocks {

struct ClothSolverFrame {
    // 진행 시간(초)이다. 0이면 진행하지 않고 법선만 다시 계산한다. 음수·비유한은 오류다.
    float deltaTime = 0.0f;
    // 메시 본마다 기준 pose → 컴포넌트 행렬이다(UE RefToLocals). 천의 usedBoneIndices가 이
    // 번호를 가리킨다.
    Span<const Mat4> boneMatrices;
    // 컴포넌트 → solver 공간 변환이다(scale 포함 — UE ComponentToLocalSpace).
    Transform3f componentToSolver;
    // solver 중력(cm/s², solver 공간)이다. interactor override면 그 값, 아니면 World 중력이다.
    Vec3 gravity{0.0f, 0.0f, ClothDefaultGravityZ};
    // 천 설정 useGravityOverride를 쓸 수 있는가다(interactor override 중이면 거짓).
    bool clothGravityOverrideAllowed = true;
    // 천 중력에 곱하는 값이다(CVar physics.cloth.gravityMultiplier).
    float gravityMultiplier = 1.0f;
    // 시간 의존 반복 수를 쓰는가다(CVar physics.cloth.disableTimeDependentIterations의 반대).
    bool timeDependentIterations = true;
    // 메시 배율이다(UE MeshScale = (float)컴포넌트 world scale의 GetMax() × (1 / LocalSpaceScale),
    // 9.6.2절). tether 배율·최대 거리·backstop 반지름·거리에 곱한다. 유한하고 > 0이어야 한다(아니면
    // Step이 InvalidArgument). tether 배율에는 delta > 0인 첫 Step과 천 설정 tetherScale이 바뀐
    // Step의 값만 쓴다(UE와 같다).
    float meshScale = 1.0f;
    // 최대 거리 배율이다(UE 컴포넌트 ClothMaxDistanceScale). 0이면 천이 skin에 붙는다. 유한하고
    // ≥ 0이어야 한다.
    float maxDistanceScale = 1.0f;
};

} // namespace rocks
