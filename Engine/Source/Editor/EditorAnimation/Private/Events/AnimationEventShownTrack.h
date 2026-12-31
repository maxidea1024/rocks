#pragma once

#include <AnimationTools/AnimationEventDraft.h>
#include <Core/Optional.h>

namespace rocks::editor {

// draft의 event가 보이는 트랙(Tracks의 자리)이다. 없는 트랙의 이벤트는 마지막 트랙에 보인다. 트랙이
// 하나도 없거나 없는 이벤트면 비어 있다.
inline Optional<uint32> ShownAnimationEventTrack(const AnimationEventDraft& draft,
                                                 uint32 event) noexcept {
    const usize count = draft.Tracks().Size();
    if (count == 0 || event >= draft.Events().Size()) {
        return {};
    }

    const int32 track = draft.Events()[event].track;
    const bool exists = track >= 0 && static_cast<usize>(track) < count;
    return Optional<uint32>(static_cast<uint32>(exists ? static_cast<usize>(track) : count - 1));
}

} // namespace rocks::editor
