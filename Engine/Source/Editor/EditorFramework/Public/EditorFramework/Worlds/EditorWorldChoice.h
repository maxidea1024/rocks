#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 패널이 볼 World를 고르는 방법이다(EditorWorldView::Choose — UE Outliner 설정 메뉴의 Worlds).
enum class EditorWorldChoice : uint8 {
    // Tryout이 돌면 주 플레이어의 World, 아니면 편집 World다.
    Auto,
    // 늘 편집 World다.
    Editor,
    // 고른 플레이어의 World다. 그 World가 없어지면 Auto로 돌아간다.
    Tryout,
    // 주 플레이어의 World만이다. 도는 것이 없으면 아무 World도 보이지 않고 다음 World를
    // 기다린다(조종을 놓은 레벨 viewport — 게임이 맵을 옮기는 동안 편집 World가 비치지 않는다).
    TryoutOnly,
};

} // namespace rocks::editor
