#pragma once

#include <Core/Optional.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 오른쪽 단추로 내용을 잡아 끄는 세로 스크롤이다(Docs/Design/UiToolkit 22.7a절 — UE
// SMultiLineEditableText IsRightClickScrolling). 끄는 동안 커서를 잠그고(23.5절) 잡은 자리에 잡은
// 손을 그린다. 문턱을 넘기 전에 놓으면 스크롤이 아니라 클릭이다(문맥 메뉴).
//
// 사용 예(요소의 OnPointerEvent):
//   if (event.type == PointerEventType::Down) { return grab_.Press(event, local); }
//   if (event.type == PointerEventType::Move) {
//       if (auto delta = grab_.Drag(event, GetGeometry(), overflows)) {
//           const float before = scroll_;
//           SetScroll(scroll_ - *delta);
//           grab_.Follow(before - scroll_);
//       }
//       return grab_.HeldReply();
//   }
//   const bool click = !grab_.IsScrolling();
//   const PointerReply reply = grab_.Release(GetGeometry());
class ROCKS_UIFRAMEWORK_API GrabScroll final {
public:
    bool IsPressed() const noexcept;
    bool IsScrolling() const noexcept;
    // 이 누름을 시작한 포인터의 사건인지다.
    bool IsFrom(const PointerEvent& event) const noexcept;

    // local은 요소 로컬 픽셀이다. capture를 잡는 reply를 돌려준다.
    PointerReply Press(const PointerEvent& event, Vec2 local) noexcept;
    // 스크롤 중이면 이번에 끈 세로 거리(로컬 픽셀)다. 문턱을 넘지 않았거나 canScroll이 거짓이면
    // 비어 있다.
    Optional<float> Drag(const PointerEvent& event, const Geometry& geometry,
                         bool canScroll) noexcept;
    // 내용이 실제로 움직인 만큼 잡은 손도 옮긴다(끝에 닿으면 멈춘다).
    void Follow(float moved) noexcept;
    // 누르고 있는 동안의 reply다(스크롤 중이면 커서를 잠근다).
    PointerReply HeldReply() const noexcept;
    // 놓았다. 스크롤했으면 커서를 잡은 자리로 되돌리는 reply다.
    PointerReply Release(const Geometry& geometry) noexcept;
    // capture를 잃었다. 스크롤 중이었으면 참이다(잡은 손을 지우게 다시 그린다).
    bool Cancel(PointerSource source, uint32 user, uint32 pointer) noexcept;

    // 스크롤 중이면 잡은 손을 그린다.
    Result<void> PaintCursor(PaintList& list, const Geometry& geometry, int32 layer) const noexcept;

private:
    bool pressed_ = false;
    bool scrolling_ = false;
    // 끈 양의 누적(절댓값)과 마지막 로컬 세로 위치다.
    float travel_ = 0;
    float lastY_ = 0;
    // 잡은 손의 로컬 자리다(내용과 함께 움직인다 — UE SoftwareCursorPosition).
    Vec2 cursor_{};
    uint32 pointer_ = 0;
    uint32 user_ = 0;
};

} // namespace rocks::ui
