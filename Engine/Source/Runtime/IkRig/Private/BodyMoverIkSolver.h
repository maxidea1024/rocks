#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <IkRig/BodyMoverIkSettings.h>
#include <IkRig/IkSolver.h>

namespace rocks {

// 목표들이 본에서 벗어난 만큼 몸통 본을 옮기고 돌린다(Docs/Design/IkRig 3.5절 — UE
// FIKRigBodyMoverSolver).
class ROCKS_IKRIG_API BodyMoverIkSolver final : public IkSolver {
public:
    BodyMoverIkSolver(BodyMoverIkSettings&& settings, Allocator& allocator) noexcept
        : settings_(Move(settings)), goals_(allocator) {
    }

    Result<bool> Bind(const IkBindContext& context, IkBindReport& report) noexcept override;
    Result<UniquePtr<IkSolverWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<IkSolver>> CloneUnbound(Allocator& allocator) const noexcept override;
    IkSolveOutcome Solve(const IkSolveInput& input, IkPose& pose,
                         IkSolverWork& work) const noexcept override;

private:
    // 메시에서 찾은 목표다.
    struct BoundGoal {
        usize goal = 0;
        uint32 bone = 0;
        double influence = 1.0;
    };

    BodyMoverIkSettings settings_;
    Array<BoundGoal> goals_;
    uint32 body_ = 0;
};

} // namespace rocks
