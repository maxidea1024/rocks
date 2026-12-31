#pragma once

#include "AnimationTimelineRow.h"

#include <Core/Text/StringView.h>
#include <ToolElements/Time/TrackLaneSource.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

// 줄의 이름과 접기와 메뉴가 있는 트랙의 소스다(Docs/Design/AnimationComposition 13.14.5절).
// 타임라인 화면은 이것만 알고, 무엇을 편집하는지는 모른다. 접기와 거르기를 소스가 갖는 까닭은
// TrackLaneSource의 줄이 화면에 보이는 줄이기 때문이다.
//
// 접기와 거르기는 바로 되지 않을 수 있다. 끄는 동안이면 놓은 뒤에 되고, 줄이 바뀌면 Revision이
// 커진다. 스레드: UI 스레드 전용이다.
class AnimationTimelineRowSource : public ui::TrackLaneSource {
public:
    // lane의 이름 쪽에 보일 것이다. 없는 줄이면 빈 것이다.
    virtual AnimationTimelineRow RowAt(usize lane) const noexcept = 0;
    // lane에 딸린 줄을 접거나 편다. 딸린 줄이 없으면 아무 일도 하지 않는다.
    virtual void SetCollapsed(usize lane, bool collapsed) noexcept = 0;
    // 거르기를 풀고 접은 줄을 펼친다. 다음 Revision부터 보인다.
    virtual void ShowAllRows() noexcept = 0;
    // 이름에 text가 든 줄만 남긴다. 대소문자를 가리지 않는다. 비우면 모두 보인다. 오류: 할당 실패.
    // 이때 앞의 것이 남는다.
    virtual Result<void> SetFilter(StringView text) noexcept = 0;
    // 줄의 메뉴를 채운다. RowAt의 menuLabel이 빈 줄에는 부르지 않는다.
    virtual Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept = 0;
    // 편집 묶음이 열리거나 닫혔다. 묶음은 AnimationTimelineRowStack이 여닫으므로 소스는 끄는 동안의
    // 상태만 비운다. 묶음을 열지 못했을 때도 닫힘을 받는다.
    virtual void SetEditing(bool isEditing) noexcept = 0;

    // row의 이름을 name으로 바꿀 수 없는 까닭이다. 비어 있으면 바꿀 수 있다. name은 앞뒤의 빈칸을
    // 자른 것이다. 자리가 아니라 번호로 받는다. 치는 동안 줄이 밀릴 수 있다.
    virtual Text RenameProblem(ui::TrackItemId row, StringView name) const noexcept {
        (void)row;
        (void)name;
        return {};
    }

    // row의 이름을 바꾼다. 없어진 줄이면 아무 일도 하지 않는다. 실패는 소스가 알린다. 그 알림이
    // 창을 닫을 수 있다.
    virtual void RenameRow(ui::TrackItemId row, StringView name) noexcept {
        (void)row;
        (void)name;
    }
};

} // namespace rocks::editor
