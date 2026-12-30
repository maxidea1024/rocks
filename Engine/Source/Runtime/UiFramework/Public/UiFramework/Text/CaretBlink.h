#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks::ui {

class Element;
class UiTimer;

// 줄 높이가 lineHeight인 글의 caret 폭(px)이다(UE FTextEditHelper::CalculateCaretWidth).
ROCKS_UIFRAMEWORK_API float CaretWidthFor(float lineHeight) noexcept;

// 편집 요소 caret의 깜박임이다(Docs/Design/UiToolkit 22.5절 — UE EditableTextDefs). 상호작용 뒤
// 잠시는 늘 보이고, 그 뒤 켜짐·꺼짐을 되풀이한다. 바뀌는 순간에만 owner를 다시 그린다.
//
// owner의 멤버로 둔다(owner보다 오래 살면 안 된다).
//
// 사용 예:
//   void OnFocusReceived(uint32) noexcept override { blink_.Restart(*this, true); }
//   void MoveCaret(...) noexcept { ...; blink_.Restart(*this, focused_); }
//   void OnFocusLost(uint32) noexcept override { blink_.Stop(*this); }
//   if (focused_ && blink_.IsVisible(*this)) { /* caret을 그린다 */ }
class ROCKS_UIFRAMEWORK_API CaretBlink final {
public:
    CaretBlink() noexcept;
    ~CaretBlink() noexcept;
    CaretBlink(const CaretBlink&) = delete;
    CaretBlink& operator=(const CaretBlink&) = delete;

    // 상호작용(타자·caret 이동·누름·초점)이 있었다. 깜박임을 처음부터 다시 세고 owner를 다시
    // 그린다. focused가 거짓이면 시각만 기억한다.
    void Restart(Element& owner, bool focused) noexcept;
    // 초점을 잃었다.
    void Stop(Element& owner) noexcept;
    // 지금 프레임에 caret을 그리는지다.
    bool IsVisible(const Element& owner) const noexcept;

private:
    // 다음 경계에 깨도록 예약한다. 타이머를 쓸 수 없는 트리는 매 프레임 다시 그린다.
    void Schedule(Element& owner) noexcept;

    SharedPtr<UiTimer> timer_;
    // 마지막 상호작용의 프레임 시각(초)이다.
    double lastInteraction_ = 0;
};

} // namespace rocks::ui
