#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/ClipSource.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetRunner.h>

namespace rocks {
class ClipRetargetRig;
struct ClipRetargetInput;
struct RetargetInput;
} // namespace rocks

namespace rocks::clip_retarget {

// 뼈대의 기준 pose와의 차이인 가산 클립(AdditiveBasePose::RefPose)을 대상의 기준에 맞춘다
// (Docs/Design/PoseRetarget 6.2절). 차이가 없는 원본의 pose를 같은 리타깃으로 옮겨 두고, 그것과의
// 차이를 대상 뼈대의 기준 pose에 얹는다.
//
//   ReferenceAdditive additive(input, allocator);
//   if (auto prepared = additive.Prepare(); !prepared) { return prepared; }
//   runner.Run(frame, local);           // 키마다
//   additive.Apply(frame, local);
class ReferenceAdditive {
public:
    // input이 가리키는 것은 이 객체보다 오래 살아야 한다.
    ReferenceAdditive(const ClipRetargetInput& input, Allocator& allocator) noexcept;

    // 이 클립에 필요한지다.
    static bool IsNeeded(const ClipRetargetInput& input) noexcept;

    // 오류: RetargetRunner::Bind의 것, OutOfMemory.
    Result<void> Prepare() noexcept;

    // frame을 옮긴 local을 뼈대의 기준에 얹은 것으로 바꾼다. 키의 차례대로 부른다. 할당하지 않는다.
    void Apply(const RetargetInput& frame, Span<Transform3f> local) noexcept;

private:
    // 클립에 있는 본을 원본 뼈대의 기준 pose로 바꾼 pose를 source_에 채운다.
    Result<void> FillSource(Allocator& allocator) noexcept;

    const ClipRetargetInput* input_;
    AdditiveType type_;
    RetargetRunner runner_;
    // 차이가 없는 원본의 component pose다.
    Array<Transform3f> source_;
    // 그것을 옮긴 대상의 local이다. 키마다 바뀐다.
    Array<Transform3f> neutral_;
    // 대상 메시의 진짜 본 모두다.
    Array<uint16> bones_;
};

} // namespace rocks::clip_retarget
