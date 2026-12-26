#pragma once

#include <AnimationGraph/AnimationPlaybackRecord.h>
#include <AnimationGraph/AnimationPoseRecord.h>
#include <AnimationGraph/AnimationSyncWarning.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>

namespace rocks {

class AnimationCompositionPlayer;
struct AnimationGraphData;

// 재생의 시간을 옮기는 진행 하나의 인자다(AnimationSyncGroups::Advance).
struct AnimationSyncUpdate {
    const AnimationGraphData* data = nullptr;
    // 이번 갱신에서 적은 순서다.
    Span<const AnimationPlaybackRecord> playbacks;
    // pose 노드마다 하나다.
    Span<const AnimationPoseRecord> records;
    // 이번 갱신과 마지막으로 성공한 갱신의 번호다.
    uint64 update = 0;
    uint64 succeeded = 0;
    double deltaSeconds = 0.0;
    // 그룹을 이끌 수 있는 컴포지션이다. nullptr이면 없다.
    const AnimationCompositionPlayer* compositions = nullptr;
    // 알림을 여기에 더한다. 비어 있지 않아야 한다.
    Array<AnimationSyncWarning>* warnings = nullptr;
};

} // namespace rocks
