#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <IkRig/IkRigSolveState.h>
#include <PoseRetarget/RetargetGoal.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// IK step이 캐릭터마다 갖는 것이다.
class IkRetargetWork final : public RetargetStepWork {
public:
    explicit IkRetargetWork(Allocator& allocator) noexcept
        : state(allocator), goals(allocator), stepWorks(allocator), isRunning(allocator) {
    }

    void Forget() noexcept override {
        state.Forget();
        for (const UniquePtr<RetargetStepWork>& work : stepWorks) {
            work->Forget();
        }
    }

    IkRigSolveState state;
    // 연결한 rig의 GoalBones와 같은 차례다.
    Array<RetargetGoal> goals;
    // 도는 목표 step과 같은 차례다.
    Array<UniquePtr<RetargetStepWork>> stepWorks;
    // 그 목표 step이 이번 프레임에 도는지다.
    Array<bool> isRunning;
    // 마지막 Run의 LOD와, 그때 IK를 풀었는지다. Describe가 읽는다.
    uint32 lod = 0;
    bool isSolved = false;
};

} // namespace rocks
