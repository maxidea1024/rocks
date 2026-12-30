#pragma once

#include "AudioInspectorTableRow.h"

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
struct PointerEvent;

} // namespace rocks::ui

namespace rocks::editor {

// Audio Inspector의 테이블이 모두 쓰는 목록 다루기다(Docs/Design/AudioSystem 3.61.5절).

class AudioInspectorPreferences;

// 테이블의 열을 보일지를 사용자 설정에 남기는 자리다.
struct AudioInspectorColumnStore {
    AudioInspectorPreferences& preferences;
    // 설정에서 테이블을 가리키는 이름이다(언어와 상관없다). 비면 남기지 않는다.
    StringView table;
    // 열을 처음에 보일지다. null이면 모두 보인다.
    bool (*shownAtFirst)(usize column) noexcept = nullptr;

    // 저장한 것까지 본, column을 지금 보일지다.
    bool Shows(usize column, StringView id) const noexcept;
};

// 열이 바뀌면(끌기, 숨기기) 붙은 행이 칸을 다시 놓고, 보이거나 숨긴 열만 store에 남기게 잇는다.
// 열을 모두 넣은 뒤 부른다. header와 list는 같은 화면이 쥐고 preferences는 화면보다 오래 산다.
// 오류: 열이 64개를 넘으면 InvalidArgument, 할당 실패 OutOfMemory.
Result<void> LinkAudioInspectorColumns(Allocator& allocator, ui::HeaderRow& header,
                                       ui::ListView& list,
                                       const AudioInspectorColumnStore& store) noexcept;

// 소스의 줄이 바뀐 뒤 보이는 줄을 맞춘다. 스크롤 자리를 그대로 둔다. ListView는 맨 위 항목을 따라
// 움직이지만, 값으로 정렬한 테이블에서 그러면 화면이 계속 밀린다.
void RefreshAudioInspectorList(ui::ListView& list, uint32 count) noexcept;

// 붙은 행마다 부른다.
void ForEachAudioInspectorRow(ui::ListView& list,
                              const Delegate<void(AudioInspectorTableRow&)>& visit) noexcept;

// key의 붙은 행이다(화면 밖이면 null).
AudioInspectorTableRow* FindAudioInspectorRow(const ui::ListView& list, uint64 key) noexcept;

// 목록 위에서 오른쪽 단추를 놓은 이벤트면 그 줄의 메뉴를 연다. 고르지 않은 줄이면 그것만 고른다.
// menu는 view의 자식이고 왼쪽 위에 크기 없이 놓인다. 이벤트를 다뤘으면 참이다.
bool OpenAudioInspectorRowMenu(const ui::Element& view, ui::ListView& list, ui::MenuAnchor& menu,
                               const ui::PointerEvent& event) noexcept;

} // namespace rocks::editor
