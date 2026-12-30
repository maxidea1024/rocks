#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <IkRig/LimbIkOptions.h>
#include <IkRig/StretchLimbSquashMode.h>

// UE 5.8 IKRig 솔버의 식을 그대로 옮긴 것이다(Plugins/Animation/IKRig/Source/IKRig/Private/Rig/
// Solvers). 엔진의 구현과 견주는 데만 쓴다. 사슬은 본 MaximumReferenceBones개까지다.
namespace rocks::ik_test {

inline constexpr usize MaximumReferenceBones = 8;

// FLimbSolver::Solve다(비틀기와 UE의 무릎 기억은 뺐다). transforms는 사슬의 component 변환이고
// lengths는 그 본에서 앞 본까지의 길이다. 되풀이하는 수는 UE의 뜻(적은 수보다 하나 적게 돈다)이다.
// 되풀이하다가 나아가지 못했거나, 마지막 뼈의 길이를 맞추기 전에 거리를 재서 목표에 닿지 않았는데
// 멈췄으면 거짓을 준다. 엔진의 구현은 그때 다르게 푼다.
bool ReferenceSolveLimb(Span<Transform3d> transforms, Span<const double> lengths, const Vec3d& goal,
                        const Quatd& goalRotation, const LimbIkOptions& options,
                        int32 maxIterations) noexcept;

struct ReferenceStretch {
    bool enableStretching = true;
    double maximumStretchDistance = -1.0;
    double stretchStartPercent = 0.95;
    bool orientToGoal = true;
    double rotateEndBoneWithGoal = 1.0;
    int32 iterations = 8;
    StretchLimbSquashMode squashMode = StretchLimbSquashMode::Uniform;
    double squashStrength = 50.0;
};

// FIKRigStretchLimbSolver::Solve다. reference는 기준 pose의 자리이고 lengths는 뼈의 길이다(0번은
// 0 — 길이 합에서 시작 본 위의 길이를 뺀 것이 UE와 다르다).
void ReferenceSolveStretchLimb(Span<Transform3d> transforms, Span<const Vec3d> reference,
                               Span<const double> lengths, const Vec3d& goal,
                               const Quatd& goalRotation,
                               const ReferenceStretch& settings) noexcept;

// FIKRigPoleSolver::Solve의 세기 1이다.
void ReferenceSolvePole(Span<Transform3d> transforms, const Vec3d& goal) noexcept;

// GetRotationFromDeformedPoints다.
Quatd ReferenceRotationFromPoints(Span<const Vec3d> initial, Span<const Vec3d> current) noexcept;

} // namespace rocks::ik_test
