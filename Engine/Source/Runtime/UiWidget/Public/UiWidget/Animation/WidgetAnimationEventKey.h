#pragma once

#include <Core/Guid.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 애니메이션 이벤트 키 하나다(UE 이벤트 트랙 trigger 키 — Docs/Design/UiToolkit/53-Ut6Completion/
// 53.06-Uh2Design.ko.md 53.6.3절 1항). 재생 시간이 time(초)을 지나면 재생 위젯(controller 클래스)의
// 멤버 함수 function(함수 id — ROCKS_FUNCTION)을 한 번 부른다. 함수는 매개변수와 반환 값이 없어야
// 한다(Result<void>는 허용 — 함수 자신의 실패는 Warning).
//
// 사용 예:
//   auto click = types.FindFunctionByName(GeneratedType<MenuScreen>::Id(), "PlayClick");
//   if (click) {
//       (void)clip.AddEventKey(0.5f, click.Value().Schema().id);
//   }
ROCKS_STRUCT()
struct WidgetAnimationEventKey {
    ROCKS_GENERATED_BODY()

    // 키 시각이다(0 이상 애니메이션 길이 이하).
    ROCKS_PROPERTY() float time = 0;
    // 부를 controller 멤버 함수의 id다.
    ROCKS_PROPERTY() Guid function {};
};

} // namespace rocks::ui
