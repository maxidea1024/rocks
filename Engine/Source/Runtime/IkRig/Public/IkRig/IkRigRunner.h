#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkGoal.h>
#include <IkRig/IkPose.h>
#include <IkRig/IkResolvedGoal.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigSolveInput.h>
#include <IkRig/IkRigSolveResult.h>
#include <IkRig/IkSolverWork.h>

namespace rocks {

// 캐릭터 하나의 풀이다(Docs/Design/IkRig 5.1절 — UE FIKRigProcessor). 목표의 값과 솔버의 기억을
// 갖는다. 한 번에 한 스레드에서만 쓴다.
//
//   IkRigRunner runner(allocator);
//   if (auto bound = runner.Bind(binding.Value()); !bound) { ... }   // 메시가 바뀔 때만
//   (void)runner.SetGoal(hand);                                      // 값이 바뀔 때만
//   const IkRigSolveResult result = runner.Solve({componentToWorld}, localPose); // 매 프레임
class ROCKS_IKRIG_API IkRigRunner {
public:
    explicit IkRigRunner(Allocator& allocator) noexcept;
    IkRigRunner(IkRigRunner&&) noexcept = default;
    IkRigRunner& operator=(IkRigRunner&&) noexcept = default;

    // binding으로 바꾼다. SetGoal로 준 값은 이름이 같은 목표가 있으면 남고, 솔버의 기억은
    // 지운다. 이미 연결한 것이면 아무것도 하지 않는다. binding은 비어 있지 않아야 한다. 오류:
    // OutOfMemory(앞의 연결이 남는다).
    Result<void> Bind(SharedPtr<const IkRigBinding> binding) noexcept;

    // 연결한 것이다. 연결하지 않았으면 nullptr이다.
    const IkRigBinding* Binding() const noexcept {
        return binding_.Get();
    }

    // 목표의 값을 준다. ClearGoals까지 남는다. 연결한 뒤에 부른다. 목표의 본이 메시에 없으면 값만
    // 갖고 있는다. 오류: 값이 유한하지 않으면 InvalidArgument, rig에 없는 이름이면 NotFound(둘 다
    // 앞의 값이 남는다).
    Result<void> SetGoal(const IkGoal& goal) noexcept;

    // SetGoal로 준 값을 모두 지운다. 목표가 본의 자리로 돌아간다.
    void ClearGoals() noexcept;

    // 솔버가 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 다시 시작할 때 부른다.
    void Forget() noexcept;

    // local(본마다의 부모 기준 변환)을 목표에 맞게 고친다. 연결한 뒤에 부르고, local의 길이는 본
    // 수와 같아야 한다. 할당하지 않는다.
    IkRigSolveResult Solve(const IkRigSolveInput& input, Span<Transform3f> local) noexcept;

    // evaluated의 본만 푼다. 나머지 칸은 읽지도 쓰지도 않는다. evaluated는 IkPose::Load와 같다.
    IkRigSolveResult Solve(const IkRigSolveInput& input, Span<Transform3f> local,
                           Span<const uint16> evaluated) noexcept;

private:
    // Template().Goals()마다의 값이다.
    struct GoalValue {
        IkGoal goal;
        int32 sourceBone = -1;
        bool isSet = false;
    };

    static IkGoal DefaultGoal(Name name) noexcept;
    IkRigSolveResult SolveLoaded(const IkRigSolveInput& input, Span<Transform3f> local) noexcept;

    Allocator* allocator_;
    SharedPtr<const IkRigBinding> binding_;
    IkPose pose_;
    Array<GoalValue> values_;
    // 아래 둘은 GoalBones, Solvers와 같은 차례다.
    Array<IkResolvedGoal> resolved_;
    Array<UniquePtr<IkSolverWork>> works_;
};

} // namespace rocks
