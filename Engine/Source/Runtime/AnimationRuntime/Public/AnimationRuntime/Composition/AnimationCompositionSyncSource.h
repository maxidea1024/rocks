#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionRange.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks {

struct AnimationCompositionData;

// 이번 프레임에 동기 그룹을 이끌 수 있는 재생이다(AnimationCompositionPlayer::CollectSyncSources —
// Docs/Design/AnimationGraph 18.9절).
struct AnimationCompositionSyncSource {
    Name group;
    // 재생의 지금 가중이다.
    float weight = 0.0f;
    // 마커는 data->syncMarkers다. 비어 있지 않다.
    const AnimationCompositionData* data = nullptr;
    // 지금 위치(타임라인의 초)다. 프레임이 끝난 뒤에 옮겼으면 마지막 범위의 끝과 다르다.
    float position = 0.0f;
    // 이번 프레임에 지나간 범위를 지난 순서로 둔 것이다. 하나 이상이다.
    Span<const AnimationCompositionRange> ranges;
};

} // namespace rocks
