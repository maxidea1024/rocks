#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>

#include <Cloth/ClothSolverFrame.h>

#include "ClothSolverCloth.h"
#include "ClothSolverLod.h"
#include "ClothSolverState.h"

// ClothSolver 안에서 쓰는 단계 함수다(Docs/Design/ClothSimulation 9.2절). 더하기 쪽은
// ClothSolverSetup.cpp, 진행 쪽은 ClothSolverIntegration.cpp다.
namespace rocks::cloth_solver {

// 9.2.2절: sim 메시 indices를 복사하고 같은 정점을 둘 이상 가진 삼각형을 뒤에서부터
// RemoveAtSwap으로 지운다. out은 비어 있어야 한다. 실패는 할당 오류다(out은 비어 있다).
Result<void> BuildSimTriangles(const ClothSimMesh& mesh, Array<uint32>& out) noexcept;

// 9.2.3절: LOD 정점마다 skin 위치·법선(solver 공간)을 positions·normals에 쓴다. 두 span 길이는
// 정점 수다. frame.boneMatrices 길이는 호출자가 이미 보았다.
void SkinLod(const ClothingData& data, const ClothSimMesh& mesh, const ClothSolverFrame& frame,
             Span<Vec3> positions, Span<Vec3> normals) noexcept;

// 9.2.4절 1의 4: LOD 구간을 지금 skin 값(animPositions·animNormals)의 시작 pose로 놓는다.
void ResetStartPose(ClothSolverState& state, const ClothSolverLod& lod) noexcept;

// 9.2.4절 1의 6·7: LOD 구간의 질량·역질량과 고정 입자 수를 정한다. x는 시작 pose여야 한다.
void SetLodMass(ClothSolverState& state, ClothSolverLod& lod, const ClothConfig& config,
                const ClothSimMesh& mesh) noexcept;

// 9.2.7절: LOD 구간의 출력 법선을 x로 다시 계산한다.
void ComputeLodNormals(ClothSolverState& state, const ClothSolverLod& lod) noexcept;

// 9.2.6절 끝: 천 중력이다.
Vec3 ClothGravity(const ClothConfig& config, const ClothSolverFrame& frame) noexcept;

// 9.2.5절 4: substep 수와 반복 수다. delta는 0보다 크다.
uint32 SubstepCount(const ClothSharedConfig& config) noexcept;
uint32 IterationCount(const ClothSharedConfig& config, float delta,
                      bool timeDependentIterations) noexcept;

// 9.2.5절 3: p = x, animVelocities = (anim − oldAnim) / delta다. delta는 0보다 크다.
void PreSimulation(ClothSolverState& state, const ClothSolverLod& lod, float delta) noexcept;

// 9.2.5절 4: substep 보간 위치·법선이다.
void InterpolateAnimation(ClothSolverState& state, const ClothSolverLod& lod, float alpha) noexcept;

// 9.2.6절: 천 하나의 활성 LOD를 dt만큼 진행한다. 구속 init(강성 표)과 iterationCount번의 구속
// 반복(9.3절 순서)이 적분과 속도 갱신 사이에 낀다.
void AdvanceOneTimeStep(ClothSolverState& state, const ClothSolverCloth& cloth, ClothSolverLod& lod,
                        float dt, uint32 iterationCount) noexcept;

// UE FMath::Loge·Exp(float) 자리다. DeterministicMath double 계산을 float로 돌린다(9.2.6절 2).
float Loge(float value) noexcept;
float Exp(float value) noexcept;

// LOD sim 메시에서 대상이 target인 첫 weight map이다. 길이가 vertexCount와 다르면 없음(nullptr)이다
// (UE FPBDWeightMap·FPBDFlatWeightMapView 규칙).
const Array<float>* FindWeightMap(const ClothSimMesh& mesh, ClothWeightTarget target,
                                  usize vertexCount) noexcept;

// 9.4.3절 목록 만들기다. 모두 solver 입자 번호이고 lod 구간의 x·invM(시작 pose)을 읽는다. 결과
// 배열은 비어 있어야 한다. 실패는 할당 오류다. 가장자리 spring 후보 쌍(삼각형마다 (0, 1)·(0, 2)·(1,
// 2), 정리 뒤 — 색칠 전)이다.
Result<void> CollectEdgePairs(const ClothSolverState& state, const ClothSolverLod& lod,
                              Allocator& allocator, Array<uint32>& outPairs) noexcept;
// 굽힘 spring 후보 쌍(건너 가장자리, 정리 뒤 — 색칠 전)이다.
Result<void> CollectCrossEdgePairs(const ClothSolverState& state, const ClothSolverLod& lod,
                                   Allocator& allocator, Array<uint32>& outPairs) noexcept;
// 면적 구속(정리·bary 선택·결합 역질량 제거 뒤 — 색칠 전)이다.
Result<void> CollectAreaConstraints(const ClothSolverState& state, const ClothSolverLod& lod,
                                    Allocator& allocator, ClothAreaConstraints& out) noexcept;
// 구속마다 valence개 입자 번호를 가진 목록을 UE 탐욕 색칠 순서로 다시 늘어놓는다(같은 목록을 다시
// 칠하면 순서가 그대로다). 같은 자리의
// 기준 길이·bary(없으면 nullptr)도 같이 옮긴다.
Result<void> ColorConstraints(const ClothSolverState& state, const ClothSolverLod& lod,
                              uint32 valence, Allocator& allocator, Array<uint32>& particles,
                              Array<float>* restLengths, Array<float>* barys) noexcept;

// 9.4절: LOD 하나의 가장자리·굽힘 spring·면적 구속을 만든다(켜짐·weight map 번호 포함). 실패는 할당
// 오류다.
Result<void> BuildLodConstraints(const ClothSolverState& state, ClothSolverLod& lod,
                                 const ClothConfig& config, const ClothSimMesh& mesh,
                                 Allocator& allocator) noexcept;

// 9.4.2절: 강성 표를 (low, high)·dt·반복 수로 준비한다(값이 바뀌었을 때만 다시 계산).
void PrepareStiffness(ClothStiffness& stiffness, const ClothWeightedValue& value, float dt,
                      uint32 iterationCount) noexcept;

// 9.4.2절 HasWeightMap: 표가 1칸보다 크고 |low − high| > 1e-4다(준비한 값 기준).
bool UsesWeightMap(const ClothStiffness& stiffness) noexcept;

// 9.4.4절: 구속 묶음 하나를 색칠 순서대로 p에 한 번 적용한다.
void ApplySprings(ClothSolverState& state, const ClothSpringConstraints& springs) noexcept;
void ApplyAreas(ClothSolverState& state, const ClothAreaConstraints& areas) noexcept;

} // namespace rocks::cloth_solver
