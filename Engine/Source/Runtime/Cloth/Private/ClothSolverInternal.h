#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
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

// 9.2.6절: 천 하나의 활성 LOD를 dt만큼 진행한다. 구속 init·반복(9.3절)은 CX3b부터 이 안에 낀다.
void AdvanceOneTimeStep(ClothSolverState& state, const ClothSolverCloth& cloth,
                        const ClothSolverLod& lod, float dt) noexcept;

} // namespace rocks::cloth_solver
