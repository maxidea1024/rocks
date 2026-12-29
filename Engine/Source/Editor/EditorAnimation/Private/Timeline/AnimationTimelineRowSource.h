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
    // 이름에 text가 든 줄만 남긴다. 대소문자를 가리지 않는다. 비우면 모두 보인다. 오류: 할당 실패.
    // 이때 앞의 것이 남는다.
    virtual Result<void> SetFilter(StringView text) noexcept = 0;
    // 줄의 메뉴를 채운다. RowAt의 menuLabel이 빈 줄에는 부르지 않는다.
    virtual Result<void> FillRowMenu(usize lane, ui::MenuBuilder& menu) noexcept = 0;
};

} // namespace rocks::editor
