#pragma once

#include <Core/Error.h>
#include <Object/AssetId.h>
#include <TerrainTools/Spline/TerrainSplineMeshIssueKind.h>

namespace rocks {

// spline 메시를 놓다가 만난 문제다(Docs/Design/Terrain 8.13.4절). TerrainSplineLayerIssue처럼
// 로그로 남기지 않고 돌려준다. 같은 문제는 지형마다 한 번이다.
struct TerrainSplineMeshIssue {
    TerrainSplineMeshIssueKind kind = TerrainSplineMeshIssueKind::UnreadableMesh;
    // 문제의 메시다. BadPlacement면 그 segment에서 처음 고른 메시다.
    AssetId mesh;
    // UnreadableMesh일 때의 오류다. 아니면 None이다.
    ErrorCode error = ErrorCode::None;

    friend bool operator==(const TerrainSplineMeshIssue&,
                           const TerrainSplineMeshIssue&) noexcept = default;
};

} // namespace rocks
