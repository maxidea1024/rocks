#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 패널이 볼 World를 고르는 방법이다(EditorWorldView::Choose — UE Outliner 설정 메뉴의 Worlds).
enum class EditorWorldChoice : uint8 {
    // Tryout이 돌면 그 World, 아니면 편집 World다.
    Auto,
    // 늘 편집 World다.
    Editor,
    // Tryout World다. 도는 것이 없으면 Auto로 돌아간다.
    Tryout,
};

} // namespace rocks::editor
