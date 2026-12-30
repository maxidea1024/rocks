#pragma once

#include <AnimationRuntime/PoseChannels.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

// 자세와 커브와 속성 한 벌을 담는 자리다(Docs/Design/AnimationGraph 14.7절). 자세는 메시의 본마다
// 하나이고 계산할 본의 칸만 뜻이 있다. 속성은 계산할 본의 것만 있다. 가산 pose면 차이값이다.
class AnimationPoseBuffer {
public:
    explicit AnimationPoseBuffer(Allocator& allocator) noexcept
        : local_(allocator), channels_(allocator) {
    }

    // 오류: 할당 실패.
    Result<void> Initialize(uint32 boneCount) noexcept {
        return local_.TryResize(boneCount);
    }

    Span<Transform3f> Local() noexcept {
        return local_.View();
    }

    Span<const Transform3f> Local() const noexcept {
        return local_.View();
    }

    PoseChannels& Channels() noexcept {
        return channels_;
    }

    const PoseChannels& Channels() const noexcept {
        return channels_;
    }

private:
    Array<Transform3f> local_;
    PoseChannels channels_;
};

} // namespace rocks
