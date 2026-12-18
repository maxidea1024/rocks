#pragma once

#include <Core/Guid.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <UiWidget/Animation/WidgetAnimationEvent.h>

namespace rocks::ui {

// 에셋에 저장하는 애니메이션 사건 결합이다(UE UWidgetAnimationDelegateBinding — Docs/Design/
// UiToolkit/53-Ut6Completion/53.06-Uh2Design.ko.md 53.6.3절 3항). 인스턴스를 만들 때 UserWidget
// 사건 결합(UserWidget::BindToAnimationEvent)으로 등록되고, 사건이 나면 controller 멤버 함수
// function을 부른다. animation은 애니메이션 stable ID, userTag가 None이면 모든 재생, 아니면 그
// tag 재생에만 부른다. 함수 규칙은 이벤트 키와 같다(매개변수·반환 값 없음).
//
// 사용 예:
//   WidgetAnimationEventBinding binding;
//   binding.animation = fade.StableId();
//   binding.event = WidgetAnimationEvent::Finished;
//   binding.function = closeFunctionId;
//   (void)asset.AddAnimationEventBinding(binding);
ROCKS_STRUCT()
struct WidgetAnimationEventBinding {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid animation {};
    ROCKS_PROPERTY() WidgetAnimationEvent event = WidgetAnimationEvent::Started;
    ROCKS_PROPERTY() Guid function {};
    ROCKS_PROPERTY() Name userTag {};
};

} // namespace rocks::ui
