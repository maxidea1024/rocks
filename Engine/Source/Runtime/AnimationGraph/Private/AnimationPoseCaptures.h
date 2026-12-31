#pragma once

#include <AnimationGraph/AnimationPoseSpace.h>
#include <AnimationGraph/Trace/AnimationCapturedPose.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class AnimationPoseBuffer;
class PoseSkeleton;

#if ROCKS_WITH_EDITOR_DATA

// 인스턴스가 남길 자세의 목록과 남긴 것이다(Docs/Design/AnimationGraph 28.2절). 부탁은 정한 수의
// 평가 동안만 살아 있다. 부탁이 없는 인스턴스에는 이 객체가 없다.
//
// 수명: 인스턴스가 갖는다. 평가마다 Begin, 노드마다 Capture, End 순서로 부른다.
class AnimationPoseCaptures final {
public:
    explicit AnimationPoseCaptures(Allocator& allocator) noexcept
        : allocator_(allocator), entries_(allocator), local_(allocator) {
    }

    // keys를 더하거나 늘린다. 새 열쇠가 있었으면 참이다. 오류: 할당 실패. 그때까지 더한 것은
    // 남는다.
    Result<bool> Ask(Span<const AnimationPoseCaptureKey> keys) noexcept;
    const AnimationCapturedPose* Find(const AnimationPoseCaptureKey& key) const noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    // 화면의 자세를 만드는 평가를 시작한다. 끝난 부탁을 버리고, 남은 것은 돌지 않은 것으로 둔다.
    void Begin() noexcept;
    // 노드가 낸 pose를 부탁한 것이면 남긴다. Begin과 End 사이가 아니면 아무것도 하지 않는다. 다시
    // 부르면 뒤의 것이 남는다. 자리를 잡지 못하면 그 노드만 남지 않는다.
    void Capture(const AnimationPoseCaptureKey& key, AnimationPoseSpace space,
                 const PoseSkeleton& skeleton, Span<const uint16> bones,
                 const AnimationPoseBuffer& pose) noexcept;
    // 평가가 끝났다. 실패했으면 남긴 것이 없다.
    void End(bool succeeded) noexcept;

    bool IsCapturing() const noexcept {
        return isCapturing_;
    }

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : pose(allocator) {
        }

        AnimationCapturedPose pose;
        // 앞으로 남길 평가의 수다.
        uint32 remaining = 0;
    };

    Result<void> Fill(AnimationCapturedPose& out, AnimationPoseSpace space,
                      const PoseSkeleton& skeleton, Span<const uint16> bones,
                      const AnimationPoseBuffer& pose) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    // 자세를 더하고 회전을 정규화하는 자리다.
    Array<Transform3f> local_;
    // Begin을 부른 수다.
    uint64 evaluation_ = 0;
    bool isCapturing_ = false;
    bool hasWarned_ = false;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
