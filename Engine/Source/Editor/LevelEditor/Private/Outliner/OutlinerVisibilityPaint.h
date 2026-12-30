#pragma once

#include <EditorBackend/Documents/DocumentId.h>
#include <UiCore/Geometry.h>

namespace rocks::editor {

// 눈 칸 누름에서 놓음까지의 칠하기 하나다(Docs/Design/RocksStrata 44.4.2절 4 — UE
// FVisibilityDragDropOp). 지나간 행이 모두 이 Transaction 하나에 든다.
struct OutlinerVisibilityPaint {
    DocumentId document{};
    uint64 transaction = 0;
    // 칠하는 값이다(누른 항목의 반대).
    bool visible = true;
    // 눈 열의 좌우 끝이다(창 좌표 — 열을 벗어난 동안은 칠하지 않는다, UE OnDragEnter).
    float left = 0.0f;
    float right = 0.0f;
    // 마지막 포인터 자리다(창 좌표 — 빠르게 끌어 건너뛴 행을 채운다).
    Vec2 last{};
};

} // namespace rocks::editor
