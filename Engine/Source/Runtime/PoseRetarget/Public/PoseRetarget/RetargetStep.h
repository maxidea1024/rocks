#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetBindContext.h>
#include <PoseRetarget/RetargetFrame.h>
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

    // 대상의 pose를 고친다. 이번 pose가 계산하지 않는 본은 건너뛴다. 할당하지 않는다. work는 이
    // step의 CreateWork가 만든 것이어야 한다. work와 frame이 다르면 여러 스레드에서 함께 불러도
    // 된다. 결과가 유한하지 않아 옮기지 못한 본이 있으면 거짓이다.
    virtual bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept = 0;
};

} // namespace rocks
