#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <IkRig/FullBodyIkGoal.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkHierarchy.h>

// UE 5.8 전신 솔버의 식을 그대로 옮긴 것이다(Plugins/Experimental/FullBodyIK/Source/PBIK의
// FPBIKSolver). 엔진의 구현과 견주는 데만 쓴다.
namespace rocks::ik_test {

inline constexpr usize MaximumReferenceBodies = 32;
inline constexpr usize MaximumReferenceEffectors = 8;

struct ReferenceEffector {
    uint32 bone = 0;
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
    FullBodyIkGoal settings;
};

// UE와 다르게 하기로 한 것이다(Docs/Design/IkRig 1.5절).
enum class ReferenceRules : uint8 {
    // UE 그대로다.
    Unreal,
    // 고친 것을 켠다. 엔진의 구현과 같은 답이 나와야 한다.
    Corrected,
};

// FPBIKSolver::Solve다. transforms는 뼈대의 component 변환이고 푼 뒤의 값으로 바뀐다. root의
// 자손만 바뀐다. 모든 본을 푸는 뼈대만 된다(본은 MaximumReferenceBodies개까지).
void ReferenceSolveFullBody(const IkHierarchy& hierarchy, Span<Transform3d> transforms, uint32 root,
                            Span<const ReferenceEffector> effectors,
                            const FullBodyIkSettings& settings, ReferenceRules rules) noexcept;

} // namespace rocks::ik_test
