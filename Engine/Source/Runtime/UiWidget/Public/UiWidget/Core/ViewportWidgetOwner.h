#pragma once

#include <Object/ObjectRegistry.h>

namespace rocks::ui {

// viewport layer에 붙인 UserWidget이 떨어질 때 통지받는 소유자다(UE UGameViewportSubsystem이
// 관리하는 Widget의 bIsManagedByGameViewportSubsystem 분기 — Docs/Design/UiToolkit 51.5절).
//
// 목적: 게임 viewport Subsystem처럼 붙인 Widget의 표를 가진 쪽이, Widget이 직접
// RemoveFromParent나 ReleaseElements로 떨어져도 표를 맞게 지우게 한다.
//
// 사용 예:
//   class HudTable final : public ViewportWidgetOwner {
//       void OnViewportWidgetRemoved(ObjectHandle widget) noexcept override { Erase(widget); }
//   };
//   screen.AddToViewport(objects, layer, 0, &table);
//
// 수명: 소유자는 그 Widget이 붙어 있는 동안 살아 있어야 한다. 소유자가 먼저 사라지려면 붙인
// Widget을 모두 먼저 뗀다(떼면 Widget이 소유자 포인터를 지운다).
class ViewportWidgetOwner {
public:
    virtual ~ViewportWidgetOwner() noexcept = default;

    // widget이 viewport layer에서 떨어졌다. 붙인 한 번마다 한 번 불린다. 이 안에서 같은 Widget을
    // 다시 붙이거나 다른 Widget을 떼도 된다(Widget은 부르기 전에 소유자 포인터를 지운다).
    virtual void OnViewportWidgetRemoved(ObjectHandle widget) noexcept = 0;

protected:
    ViewportWidgetOwner() noexcept = default;
    ViewportWidgetOwner(const ViewportWidgetOwner&) noexcept = default;
    ViewportWidgetOwner& operator=(const ViewportWidgetOwner&) noexcept = default;
};

} // namespace rocks::ui
