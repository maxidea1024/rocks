#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetFrame.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 원본의 pose를 보고 대상의 pose를 고치는 것 하나다(Docs/Design/PoseRetarget 2.4절 — UE
// FIKRetargetOpBase). 메시 짝마다 하나를 연결해 두고 캐릭터가 함께 쓴다. 캐릭터마다 다른 것은
// work에 있다.
//
//   auto bound = step.Bind(context);            // 메시가 바뀔 때만
//   if (!bound) { ... }                         // 메모리가 모자란다
//   if (!bound.Value()) { ... }                 // context에 적은 까닭으로 쉰다
//   auto work = step.CreateWork(allocator);     // 캐릭터마다
//   step.Run(frame, *work.Value());             // 매 프레임
class ROCKS_POSERETARGET_API RetargetStep {
public:
    RetargetStep() noexcept = default;
    RetargetStep(const RetargetStep&) = delete;
    RetargetStep& operator=(const RetargetStep&) = delete;
    virtual ~RetargetStep() noexcept = default;

    // 설정이 같고 아직 연결하지 않은 step을 만든다. 여러 스레드에서 함께 불러도 된다. 성공하면
    // 비어 있지 않은 것을 준다(어기면 단언). 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept = 0;

    // 본과 사슬을 찾아 둔다. 한 번만 부른다. 거짓이면 이 메시 짝에서 쉰다. 까닭은 context에
    // 적는다. 오류: OutOfMemory. 거짓이나 오류면 Run을 부르지 않는다.
    virtual Result<bool> Bind(RetargetBindContext& context) noexcept = 0;

    // Bind가 참을 준 뒤에 부른다. 기억이 없는 step은 고치지 않아도 된다. 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept;

    // 매 프레임 바뀌는 칸이 있을 때 쓸 설정의 사본이다(RetargetDrivenCopy). Bind가 참을 준 뒤에
    // 캐릭터마다 부른다. 정의가 DrivenFields에 칸을 적었으면 비어 있지 않은 것을 준다(어기면
    // 단언). 적지 않는 step은 고치지 않는다. 오류: OutOfMemory.
    virtual Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept;

    // 대상의 pose를 고친다. 이번 pose가 계산하지 않는 본은 건너뛴다. 할당하지 않는다. work는 이
    // step의 CreateWork가 만든 것이어야 한다. work와 frame이 다르면 여러 스레드에서 함께 불러도
    // 된다. 결과가 유한하지 않아 옮기지 못한 본이 있으면 거짓이다.
    virtual bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept = 0;

    // 마지막 Run에서 한 일을 out의 배열 끝에 더한다. 그 프레임에 돈 step만 부른다. index는 에셋의
    // step 목록에서의 번호다. 보일 것이 없는 step은 고치지 않는다. 오류: OutOfMemory.
    virtual Result<void> Describe(const RetargetStepWork& work, uint32 index,
                                  RetargetRunInfo& out) const noexcept;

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
    virtual void CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                             RetargetStepWork& work) const noexcept {
        (void)before;
        (void)beforeWork;
        (void)work;
    }
};

} // namespace rocks
