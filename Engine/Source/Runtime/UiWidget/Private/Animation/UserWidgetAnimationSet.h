#pragma once

#include <UiWidget/Animation/UserWidgetAnimation.h>

namespace rocks::ui {

// 애니메이션 사건 결합 하나다(UE FAnimationEventBinding — 53.6.1절 5항).
struct UserWidgetAnimationBinding {
    uint64 id = 0;
    Guid animation{};
    WidgetAnimationEvent event = WidgetAnimationEvent::Started;
    Name userTag{};
    Delegate<void()> callback;
};

// 화면이 외부 핸들과 별도로 소유하는 재생 목록과 사건 결합이다. 완료한 인스턴스는 마지막 콜백
// 전에 빠진다.
class UserWidgetAnimationSet final {
public:
    explicit UserWidgetAnimationSet(Allocator& allocator) noexcept;
    void Remove(const UserWidgetAnimation* player) noexcept;
    // animation·event·tag에 맞는 결합을 부른다(tag가 None인 결합은 늘 맞는다). 목록은 시작 때
    // 복사한다(부르는 중 더하거나 지운 결합은 이번 알림에 영향이 없다).
    void Notify(Guid animation, WidgetAnimationEvent event, Name tag) noexcept;

    Array<SharedPtr<UserWidgetAnimation>> players;
    Array<SharedPtr<UserWidgetAnimationBinding>> bindings;
    uint64 nextBinding = 1;
};

} // namespace rocks::ui
