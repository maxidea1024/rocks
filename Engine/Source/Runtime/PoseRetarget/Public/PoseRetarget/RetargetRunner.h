#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetBinding.h>
#include <PoseRetarget/RetargetInput.h>
#include <PoseRetarget/RetargetResult.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 캐릭터 하나의 리타깃이다(Docs/Design/PoseRetarget 2.1절 — UE FIKRetargetProcessor). 한 번에 한
// 스레드에서만 쓴다.
//
//   RetargetRunner runner(allocator);
//   if (auto bound = runner.Bind(binding.Value()); !bound) { ... }     // 메시가 바뀔 때만
//   RetargetInput input;                                               // 매 프레임
//   input.source = sourceMesh.ComponentSpaceTransforms();
//   const RetargetResult result = runner.Run(input, targetLocal);
class ROCKS_POSERETARGET_API RetargetRunner {
public:
    explicit RetargetRunner(Allocator& allocator) noexcept;
    RetargetRunner(RetargetRunner&&) noexcept = default;
    RetargetRunner& operator=(RetargetRunner&& other) noexcept;

    // binding으로 바꾸고 step의 기억을 지운다. 이미 연결한 것이면 아무것도 하지 않는다. binding은
    // 비어 있지 않아야 한다. 오류: OutOfMemory(앞의 연결이 남는다).
    Result<void> Bind(SharedPtr<const RetargetBinding> binding) noexcept;

    // 같은 에셋에서 프로필만 바꿔 만든 binding으로 바꾸고, step의 기억을 잇는다
    // (Docs/Design/PoseRetarget 5.2절). 고정한 발은 그 자리에 있고 필터도 이어진다. 새 연결에 없는
    // step의 기억은 버린다. 두 연결의 메시가 다르면 Bind와 같다. 오류: Bind와 같다. 실패하면 앞의
    // 연결과 기억이 남는다.
    //
    //   auto made = variants.Find(access, activeProfiles);              // 프로필이 바뀔 때만
    //   auto binding = bindings.Find(made.Value(), {source, target});
    //   if (auto changed = runner.SwitchProfiles(binding.Value()); !changed) { ... }
    Result<void> SwitchProfiles(SharedPtr<const RetargetBinding> binding) noexcept;

    // 연결한 것이다. 연결하지 않았으면 nullptr이다.
    const RetargetBinding* Binding() const noexcept {
        return binding_.Get();
    }

    // step이 앞 프레임에서 기억한 것을 지운다. 순간 이동하거나 클립을 처음부터 다시 틀 때 부른다.
    void Forget() noexcept;

    // 원본의 pose를 옮겨 대상의 본마다의 부모 기준 변환을 targetLocal에 쓴다. 앞에 든 값은 읽지
    // 않는다. 연결한 뒤에 부르고, targetLocal의 길이는 대상의 본 수와 같아야 한다. 할당하지
    // 않는다.
    RetargetResult Run(const RetargetInput& input, Span<Transform3f> targetLocal) noexcept;

    // evaluated의 본만 쓴다. evaluated는 오름차순이고 부모를 모두 포함해야 한다
    // (RequiredBones::Evaluate).
    RetargetResult Run(const RetargetInput& input, Span<Transform3f> targetLocal,
                       Span<const uint16> evaluated) noexcept;

private:
    Result<void> Connect(SharedPtr<const RetargetBinding> binding, bool keepsMemory) noexcept;
    RetargetResult RunLoaded(const RetargetInput& input, Span<Transform3f> targetLocal) noexcept;
    void LoadSource(const RetargetInput& input, RetargetResult& result) noexcept;

    Allocator* allocator_;
    SharedPtr<const RetargetBinding> binding_;
    Array<Transform3d> source_;
    IkPose target_;
    // 연결의 Steps와 같은 차례다.
    Array<UniquePtr<RetargetStepWork>> works_;
};

} // namespace rocks
