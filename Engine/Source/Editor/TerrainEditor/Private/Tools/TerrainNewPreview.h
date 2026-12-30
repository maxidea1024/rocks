#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPreviewLines.h"

#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainEditor/Tools/TerrainNewPlacement.h>

namespace rocks {

namespace editor {

class EditorViewportProjection;
class SceneViewElements;

} // namespace editor

// 새 지형의 미리보기 평면이다(Docs/Design/Terrain 7.9.4절 — UE FLandscapeToolNewLandscape::Render).
// 모서리와 변, region과 component와 section 경계를 선으로 그린다. quad 선은 한 칸이 화면에서
// 4픽셀보다 큰 곳에만 그린다.
//
// 사용 예:
//   auto drawn = TerrainNewPreview::Append(placement, settings.Sizing(), 2, projection, elements);
struct TerrainNewPreview {
    // 모서리에서 다른 색으로 보이는 길이다(component 한 변에 대한 비).
    static constexpr double CornerLength = TerrainPreviewLines::CornerLength;

    // 가운데를 원점으로 하고 한 칸이 quad 하나인 좌표에서 world로 가는 변환이다.
    static Transform Frame(const TerrainNewPlacement& placement) noexcept;

    // 미리보기 선을 더한다. gridSize는 region 한 변의 component 수이고 0이면 region이 없다. 오류:
    // 할당 실패 OutOfMemory.
    static Result<void> Append(const TerrainNewPlacement& placement, const TerrainSizing& sizing,
                               int32 gridSize, const editor::EditorViewportProjection& projection,
                               editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
