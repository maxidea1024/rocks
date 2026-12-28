#pragma once

#include <Base/Types.h>
#include <IkRig/IkSolver.h>
#include <IkRig/SetTransformIkSettings.h>

namespace rocks {

// 본 하나를 목표의 자리로 바로 옮긴다(Docs/Design/IkRig 3.6절 — UE FIKRigSetTransform).
class ROCKS_IKRIG_API SetTransformIkSolver final : public IkSolver {
public:
    explicit SetTransformIkSolver(const SetTransformIkSettings& settings) noexcept
        : settings_(settings) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    SetTransformIkSettings settings_;
    uint32 bone_ = 0;
    usize goal_ = 0;
};

} // namespace rocks
