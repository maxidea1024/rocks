#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::ui {

struct Geometry;
class PaintList;

} // namespace rocks::ui

namespace rocks::editor {

// 메시 편집기 목록 행의 바탕을 정하는 상태다. 앞선 것이 이긴다.
struct MeshListRowLook {
    bool selected = false;
    bool hovered = false;
    // 하나 걸러 어둡게 칠하는 행이다.
    bool alternate = false;
};

// 목록 행의 바탕을 컴포넌트 트리 행과 같은 색으로 칠한다. 모두 거짓이면 칠하지 않는다. 행의
// OnPaint가 부른다. 오류: 그리기 목록의 오류.
Result<void> PaintMeshListRow(ui::PaintList& list, const ui::Geometry& geometry,
                              const MeshListRowLook& look, int32 layer) noexcept;

} // namespace rocks::editor
