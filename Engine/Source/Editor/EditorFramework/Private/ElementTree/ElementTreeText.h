#pragma once

#include "ElementTreeEntry.h"

#include <Localization/Text.h>

namespace rocks::editor {

// Element Tree 칸·세부 글이다(28.5절 7). 위치·크기는 정수로 반올림한 Localized 서식, 보이기는
// enum 이름(UE EVisibility::ToString처럼 번역하지 않는다)이다.
Text ElementTreeVisibilityText(ui::Visibility visibility) noexcept;
// "{X} × {Y}"다.
Text ElementTreeSizeText(Vec2 size) noexcept;
// "{X}, {Y}"다.
Text ElementTreePositionText(Vec2 position) noexcept;
// 고른 행의 세부다: 형식 계보("TextLabel > Element"), 위치·크기, 자식 수. 계보를 만들지 못하면
// (할당 실패) 형식 이름만이다.
Text ElementTreeDetailsText(Allocator& allocator, const ElementTreeEntry& entry) noexcept;
// 요소가 이미 사라진 행의 세부 "(released)"다.
Text ElementTreeReleasedText() noexcept;
// 제목 없는 창의 콤보 글 "(untitled window)"다.
Text ElementTreeUntitledWindowText() noexcept;

} // namespace rocks::editor
