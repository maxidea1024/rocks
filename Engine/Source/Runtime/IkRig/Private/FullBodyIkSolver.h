#pragma once

#include "FullBodyIkJoint.h"
#include "FullBodyIkTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkSolver.h>

namespace rocks {

class FullBodyIkWork;

// 여러 목표를 함께 만족하도록 몸 전체를 움직인다(Docs/Design/IkRig 4장 — UE
// FIKRigFullBodyIKSolver, FPBIKSolver).
class ROCKS_IKRIG_API FullBodyIkSolver final : public IkSolver {
public:
    FullBodyIkSolver(FullBodyIkSettings&& settings, Allocator& allocator) noexcept
        : settings_(Move(settings)), joints_(allocator), order_(allocator), targets_(allocator),
          outputs_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    // 풀고 나서 놓을 본이다. 가지의 차례로 있다.
    struct Output {
        uint32 bone = 0;
        // 막대의 번호다. 막대가 없는 목표의 본이면 −1이다.
        int32 body = -1;
    };

    // 설정을 범위로 자른다. 유한하지 않은 값이 있으면 거짓이다.
    bool ClampSettings() noexcept;
    Result<bool> BindTargets(const IkBindContext& context, uint32 root,
                             IkBindReport& report) noexcept;
    Result<void> BindJoints(const IkBindContext& context, uint32 root) noexcept;
    void BindBoneSettings(const IkBindContext& context, IkBindReport& report) noexcept;

    // 켜진 목표로 핀을 채운다. 유한하지 않은 목표가 있으면 거짓이다.
    bool ReadGoals(const IkSolveInput& input, const IkPose& pose,
                   FullBodyIkWork& work) const noexcept;
    // 모든 목표가 이미 본의 자리에 있으면 참이다.
    bool IsAtRest(const IkPose& pose, const FullBodyIkWork& work) const noexcept;
    // 막대를 입력 pose에 놓는다.
    void ReadPose(const IkPose& pose, FullBodyIkWork& work) const noexcept;
    void FindChains(FullBodyIkWork& work) const noexcept;
    // 뿌리를 붙들었으면 목표가 다리의 길이보다 멀리 당기지 않게 한다.
    void ClampTargets(FullBodyIkWork& work) const noexcept;
    IkSolveOutcome Write(IkPose& pose, FullBodyIkWork& work) const noexcept;

    FullBodyIkSettings settings_;
    // 풀 수 있는 모든 막대다. 가지의 차례이고 0번이 맨 위 본이다. 꺼진 목표가 있으면 일부만 쓴다.
    Array<FullBodyIkJoint> joints_;
    // 맨 위 본을 뺀 막대를 끝에서 뿌리로 늘어놓은 것이다. 관절을 이 차례로 푼다.
    Array<uint32> order_;
    Array<FullBodyIkTarget> targets_;
    Array<Output> outputs_;
};

} // namespace rocks
