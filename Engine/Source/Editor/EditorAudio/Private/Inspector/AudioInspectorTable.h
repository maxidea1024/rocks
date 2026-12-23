#pragma once

#include "AudioInspectorTableRow.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Audio Inspector의 두 테이블이 함께 쓰는 목록 다루기다(Docs/Design/AudioSystem 3.61.5절).

// 열이 바뀌면(끌기, 숨기기) 붙은 행이 칸을 다시 놓게 잇는다. header와 list는 같은 화면이 쥔다.
void LinkAudioInspectorColumns(ui::HeaderRow& header, ui::ListView& list) noexcept;

// 소스의 줄이 바뀐 뒤 보이는 줄을 맞춘다. 스크롤 자리를 그대로 둔다. ListView는 맨 위 항목을 따라
// 움직이지만, 값으로 정렬한 테이블에서 그러면 화면이 계속 밀린다.
void RefreshAudioInspectorList(ui::ListView& list, uint32 count) noexcept;

// 붙은 행마다 부른다.
void ForEachAudioInspectorRow(ui::ListView& list,
                              const Delegate<void(AudioInspectorTableRow&)>& visit) noexcept;

// 창 좌표에 있는 행의 키다(없으면 0).
uint64 AudioInspectorKeyAt(ui::ListView& list, Vec2 position) noexcept;

} // namespace rocks::editor
