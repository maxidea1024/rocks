#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Spline/TerrainSplineLayerIssue.h>

namespace rocks {

// spline layer 갱신 한 번(TerrainSplineLayerUpdate::Process)의 결과다. 바뀐 것이 없으면 수가 모두
// 0이다.
struct TerrainSplineUpdateOutcome {
    // 높이나 height alpha를 바꾼 component 수다.
    uint32 heightComponents = 0;
    // weight를 바꾼 component 수다.
    uint32 weightComponents = 0;
    // 칠 layer의 문제다(처음 만난 순서, 같은 것은 한 번).
    Array<TerrainSplineLayerIssue> issues{TerrainAllocator()};

    // 읽지 못한 변조가 있어 옛 weight를 남겼는지다. 그러면 갱신을 다시 해야 한다.
    bool HasStaleWeights() const noexcept {
        for (const TerrainSplineLayerIssue& issue : issues) {
            if (issue.kind == TerrainSplineLayerIssueKind::UnreadableModulation) {
                return true;
            }
        }

        return false;
    }
};

} // namespace rocks
