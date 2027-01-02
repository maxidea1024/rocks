#pragma once

#include <EditorViewport/EditorViewportProjection.h>
#include <MeshOperations/MeshBrushSurface.h>

namespace rocks::editor {

// 요소를 집고 그리는 동안의 화면이다. 함수 하나 동안만 쓴다.
struct SkinWeightView {
    // 화면에 그린 자리를 갖는다.
    const MeshBrushSurface& surface;
    const EditorViewportProjection& projection;
    double fovDegrees = 90.0;
    // 논리 픽셀 하나의 물리 픽셀 수다.
    double dpiScale = 1.0;
};

} // namespace rocks::editor
