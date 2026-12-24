#pragma once

#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <TerrainTools/Spline/TerrainSplineLayerIssueKind.h>

namespace rocks {

// spline layer의 갱신이 칠 layer 하나에서 만난 문제다(Docs/Design/Terrain 8.12.3절). 갱신은 이것을
// 로그로 남기지 않고 돌려준다: 끄는 동안 여러 번 갱신하므로 부르는 쪽이 달라졌을 때만 알린다.
struct TerrainSplineLayerIssue {
    TerrainSplineLayerIssueKind kind = TerrainSplineLayerIssueKind::UnknownLayer;
    Name layerName;
    // UnreadableModulation일 때의 오류다. 아니면 None이다.
    ErrorCode error = ErrorCode::None;

    friend bool operator==(const TerrainSplineLayerIssue&,
                           const TerrainSplineLayerIssue&) noexcept = default;
};

} // namespace rocks
