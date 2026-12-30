#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetGoal.h>
#include <PoseRetarget/RetargetGoalBindContext.h>
#include <PoseRetarget/RetargetGoalFrame.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// IK step 안에서 목표를 고치는 것 하나다(Docs/Design/PoseRetarget 4.2절 — UE에서 Run IK Rig op의
// 자식 op). 메시 짝마다 하나를 연결해 두고 캐릭터가 함께 쓴다. 캐릭터마다 다른 것은 work에 있다.
class ROCKS_POSERETARGET_API RetargetGoalStep {
public:
    RetargetGoalStep() noexcept = default;
    RetargetGoalStep(const RetargetGoalStep&) = delete;
    RetargetGoalStep& operator=(const RetargetGoalStep&) = delete;
    virtual ~RetargetGoalStep() noexcept = default;

    // 설정이 같고 아직 연결하지 않은 step을 만든다. 여러 스레드에서 함께 불러도 된다. 성공하면
    // 비어 있지 않은 것을 준다(어기면 단언). 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetGoalStep>>
    CloneUnbound(Allocator& allocator) const noexcept = 0;

    // 사슬과 본을 찾아 둔다. 한 번만 부른다. 거짓이면 이 메시 짝에서 쉰다. 쓰지 못하는 것은
    // context에 적는다. 할 일이 없는 설정이면 적지 않고 쉰다. 오류: OutOfMemory.
    virtual Result<bool> Bind(RetargetGoalBindContext& context) noexcept = 0;

    // Bind가 참을 준 뒤에 부른다. 기억이 없는 step은 고치지 않아도 된다. 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept;

    // 매 프레임 바뀌는 칸이 있을 때 쓸 설정의 사본이다(RetargetDrivenCopy). Bind가 참을 준 뒤에
    // 캐릭터마다 부른다. 정의가 DrivenFields에 칸을 적었으면 비어 있지 않은 것을 준다(어기면
    // 단언). 적지 않는 step은 고치지 않는다. 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept;

    // 목표를 구하기 앞에서, IK와 상관없는 본을 옮긴다. IK를 끈 프레임에도 부르므로 work의 기억은
    // 쓰지 않는다. 할당하지 않는다. 옮기지 못한 본이 있으면 거짓이다.
    virtual bool MoveBones(RetargetFrame& frame, RetargetStepWork& work) const noexcept;

    // 켜진 목표를 고친다. 앞 step이 고친 목표를 받는다. 목표마다 기억이 있으면 꺼진 목표의 기억은
    // 지운다. 할당하지 않는다.
    virtual void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept;

    // IK가 끝난 pose를 고친다. IK를 풀지 않은 프레임에는 부르지 않는다. goals는 풀 때 쓴 목표다.
    // 할당하지 않는다. 옮기지 못한 본이 있으면 거짓이다.
    virtual bool Finish(RetargetFrame& frame, Span<const RetargetGoal> goals,
                        RetargetStepWork& work) const noexcept;

    // 마지막 Run에서 목표에 한 일을 goals에 적는다. goals는 RetargetGoalFrame::goals와 같은 차례다.
    // 그 프레임에 돈 step만 부른다. 보일 것이 없는 step은 고치지 않는다.
    virtual void Describe(const RetargetStepWork& work,
                          Span<RetargetRunInfo::Goal> goals) const noexcept;

    // 앞 프레임의 기억을 work에 두는 step의 종류다. 프로필을 바꿀 때 종류가 같은 step끼리만
    // CarryMemory를 부른다. 기억이 없으면 nullptr이다.
    //
    //   const void* MyStep::MemoryKind() const noexcept { return NativeTypeKey<MyStep>(); }
    virtual const void* MemoryKind() const noexcept {
        return nullptr;
    }

    // 같은 메시에 연결한 before의 기억을 이 step의 새 work로 옮긴다. 본이나 사슬마다 같은 것끼리
    // 잇고, before에 없던 것은 새로 시작하게 둔다. before는 MemoryKind가 같으므로 같은 클래스다.
    // beforeWork는 곧 버리므로 비워도 된다. 할당하지 않는다.
    virtual void CarryMemory(const RetargetGoalStep& before, RetargetStepWork& beforeWork,
                             RetargetStepWork& work) const noexcept {
        (void)before;
        (void)beforeWork;
        (void)work;
    }
};

} // namespace rocks
