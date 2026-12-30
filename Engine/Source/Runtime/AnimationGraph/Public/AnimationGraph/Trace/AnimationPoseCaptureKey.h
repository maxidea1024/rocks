#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Text/Name.h>

namespace rocks {

// 도는 그래프에서 자세를 남길 pose 노드 하나를 가리킨다(Docs/Design/AnimationGraph 28.2절).
struct AnimationPoseCaptureKey {
    // 그래프의 경로다. 주 그래프면 빈 이름이다(AnimationTracedGraph::path).
    Name graph;
    // 그 그래프의 AnimationGraphData::programHash다. 다른 판에서는 번호의 뜻이 다르다.
    ContentHash program;
    // 그 프로그램의 pose 노드 번호다(Poses).
    uint32 node = 0;

    friend bool operator==(const AnimationPoseCaptureKey&,
                           const AnimationPoseCaptureKey&) noexcept = default;
};

} // namespace rocks
