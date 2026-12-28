#pragma once

#include <Animation/ClipSource.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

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

    // 바뀌지 않는 성분을 키 하나로 접어 out에 담는다. keepsOnlyMoved이면 빠져도 틀 때 같은 자리에
    // 놓이는 본은 뺀다. 가산 클립의 빠진 본은 뼈대의 기준 pose에, 보통 클립의 것은 메시의 기준
    // pose에 놓인다. 보통 클립은 다른 클립의 기준으로도 쓰이므로 둘 다 본다. 오류: OutOfMemory.
    Result<void> TakeTracks(bool keepsOnlyMoved, bool isAdditive, Array<ClipTrack>& out) noexcept;

    // 이동 방식이 Skeleton이라 틀 때 이동 트랙을 쓰지 않는데, 이동이 기준에서 벗어난 첫 본이다.
    // 없으면 비어 있다. TakeTracks 앞에서 부른다.
    Name FindLostTranslation(bool isAdditive) const noexcept;

private:
    bool CanLeaveOut(uint32 bone, bool isAdditive, const ClipTrack& track) const noexcept;

    const PoseSkeleton* bones_;
    // boneOf_[i]가 tracks_[i]의 본이다.
    Array<uint16> boneOf_;
    Array<ClipTrack> tracks_;
};

} // namespace rocks::clip_retarget
