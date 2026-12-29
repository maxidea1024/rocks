#pragma once

#include "FullBodyIkJoint.h"
#include "FullBodyIkTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/FullBodyIkTuning.h>
#include <IkRig/IkSolver.h>

namespace rocks {

class FullBodyIkWork;

// 여러 목표를 함께 만족하도록 몸 전체를 움직인다(Docs/Design/IkRig 4장 — UE
// FIKRigFullBodyIKSolver, FPBIKSolver).
class ROCKS_IKRIG_API FullBodyIkSolver final : public IkSolver {
public:
    FullBodyIkSolver(FullBodyIkSettings&& settings, Allocator& allocator) noexcept
        : settings_(Move(settings)), bones_(allocator), joints_(allocator), order_(allocator),
          bodyOf_(allocator), targets_(allocator), goals_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    Result<bool> BindTargets(const IkBindContext& context, uint32 root,
                             IkBindReport& report) noexcept;
    Result<void> BindNodes(const IkBindContext& context, uint32 root) noexcept;
    void BindBoneSettings(const IkBindContext& context, IkBindReport& report) noexcept;

    // 켜진 목표로 핀을 채운다. 유한하지 않은 목표가 있으면 거짓이다.
    bool ReadGoals(const IkSolveInput& input, FullBodyIkWork& work) const noexcept;

    FullBodyIkSettings settings_;
    // 설정을 범위로 자른 것이다.
    FullBodyIkTuning tuning_;
    // 노드마다 본의 번호다. 풀 수 있는 모든 본이고 가지의 차례다. 꺼진 목표가 있으면 일부만 쓴다.
    Array<uint32> bones_;
    // 노드로 만든 표다(FullBodyIkModel).
    Array<FullBodyIkJoint> joints_;
    Array<uint32> order_;
    Array<int32> bodyOf_;
    Array<FullBodyIkTarget> targets_;
    // targets_마다 IkBindContext::goals의 번호다.
    Array<usize> goals_;
};

} // namespace rocks
