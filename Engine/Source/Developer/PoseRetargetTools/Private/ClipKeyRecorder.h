#pragma once

#include <Animation/ClipSource.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {
class PoseSkeleton;
}

namespace rocks::clip_retarget {

// 프레임마다의 local pose를 받아 본 트랙으로 만든다. 뼈대에 없는 본과 가상 본은 받지 않는다.
//
//   ClipKeyRecorder recorder(bones, allocator);
//   if (auto begun = recorder.Begin(keys); !begun) { ... }
//   recorder.Record(local);                          // 키마다
//   if (auto taken = recorder.TakeTracks(true, tracks); !taken) { ... }
class ClipKeyRecorder {
public:
    // bones는 이 객체보다 오래 살아야 한다.
    ClipKeyRecorder(const PoseSkeleton& bones, Allocator& allocator) noexcept;

    // 키 keys개의 자리를 잡는다. 오류: OutOfMemory.
    Result<void> Begin(uint32 keys) noexcept;

    // 다음 키를 적는다. Begin이 잡은 수까지다. local의 길이는 본 수다. 할당하지 않는다.
    void Record(Span<const Transform3f> local) noexcept;

    // 바뀌지 않는 성분을 키 하나로 접어 out에 담는다. keepsOnlyMoved이면 기준 pose와 같은 본은
    // 뺀다. 오류: OutOfMemory.
    Result<void> TakeTracks(bool keepsOnlyMoved, Array<ClipTrack>& out) noexcept;

private:
    bool StaysAtReference(uint32 bone, const ClipTrack& track) const noexcept;

    const PoseSkeleton* bones_;
    // boneOf_[i]가 tracks_[i]의 본이다.
    Array<uint16> boneOf_;
    Array<ClipTrack> tracks_;
};

} // namespace rocks::clip_retarget
