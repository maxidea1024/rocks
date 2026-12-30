#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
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

// 캐릭터 하나의 목표 값과 솔버의 기억이다(Docs/Design/IkRig 5.1절). pose는 부르는 쪽이 갖는다.
// pose가 따로 없으면 IkRigRunner를 쓴다. 한 번에 한 스레드에서만 쓴다.
//
//   IkRigSolveState state(allocator);
//   if (auto bound = state.Bind(binding.Value()); !bound) { ... }    // 메시가 바뀔 때만
//   (void)state.SetGoal(hand);                                       // 값이 바뀔 때만
//   const IkRigSolveResult result = state.Solve({componentToWorld}, pose); // 매 프레임
class ROCKS_IKRIG_API IkRigSolveState {
public:
    explicit IkRigSolveState(Allocator& allocator) noexcept;
    IkRigSolveState(IkRigSolveState&&) noexcept = default;
    IkRigSolveState& operator=(IkRigSolveState&& other) noexcept;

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

    // goal의 sourceBone이 지금 메시에 없는지다. 참이면 그 목표는 본의 자리에 머문다. 연결한 뒤에
    // 부른다. sourceBone을 주지 않았거나 모르는 목표면 거짓이다. 메시를 바꾸면 답도 바뀐다.
    bool IsSourceBoneMissing(Name goal) const noexcept;

    // SetGoal로 준 값을 지운다. 목표가 본의 자리로 돌아간다. 연결한 뒤에 부른다. 오류: rig에 없는
    // 이름이면 NotFound.
    Result<void> ClearGoal(Name goal) noexcept;
    void ClearGoals() noexcept;

    // 솔버가 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 다시 시작할 때 부른다.
    void Forget() noexcept;

    // 지금 pose를 입력으로 보고 목표에 맞게 고친다. 연결한 뒤에 부른다. pose의 뼈대는 연결한 메시와
    // 본의 수와 차례가 같아야 한다. 기준 pose는 달라도 된다. 할당하지 않는다.
    IkRigSolveResult Solve(const IkRigSolveInput& input, IkPose& pose) noexcept;

    // 마지막 Solve에서 솔버가 본 목표다. 순서는 Binding()->GoalBones()와 같다. 디버그 표시가 쓴다.
    // 풀기 전에는 모두 기본값이다.
    Span<const IkResolvedGoal> ResolvedGoals() const noexcept {
        return resolved_.View();
    }

private:
    // Template().Goals()마다의 값이다.
    struct GoalValue {
        // goal이 쓸 sourceBone의 번호다. 없으면 음수다.
        int32 SourceBone() const noexcept {
            return goal.sourceBone == Name{} ? -1 : foundBone;
        }

        IkGoal goal;
        // 마지막으로 찾은 본의 이름과 번호다. 목표를 지워도 남겨, 매 프레임 지우고 다시 주어도 다시
        // 찾지 않는다.
        Name foundName;
        int32 foundBone = -1;
    };

    static IkGoal DefaultGoal(Name name) noexcept;

    Allocator* allocator_;
    SharedPtr<const IkRigBinding> binding_;
    Array<GoalValue> values_;
    // 아래 둘은 GoalBones, Solvers와 같은 차례다.
    Array<IkResolvedGoal> resolved_;
    Array<UniquePtr<IkSolverWork>> works_;
};

} // namespace rocks
