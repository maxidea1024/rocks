#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 내용의 오른쪽을 나눠 쓰는 칸이다(Docs/Design/RocksStrata 20.13절). 칸이 없으면 내용이 전부를
// 쓴다. 칸의 폭은 픽셀로 정하므로 창의 크기를 바꿔도 그대로이고, 왼쪽 끝을 끌어 바꾼다.
//
// 사용 예:
//   auto area = SharedPtr<SideDrawerArea>::TryMake(allocator, allocator);
//   (void)area.Value()->SetContent(dockArea);
//   area.Value()->SetOnWidthChanged(Delegate<void(float)>::CreateLambda(
//       [&](float width) noexcept { settings.width = width; }));
//   (void)area.Value()->SetSide(panel);   // 열기
//   (void)area.Value()->SetSide({});      // 닫기
//
// UI 스레드 전용이다.
class ROCKS_TOOLELEMENTS_API SideDrawerArea final : public Element {
    ROCKS_UI_ELEMENT(SideDrawerArea, Element)

public:
    static constexpr float DefaultWidth = 480;
    static constexpr float DefaultMinWidth = 320;
    // 칸을 넓혀도 내용에 남는 폭이다. 창이 좁으면 칸의 최소 폭이 먼저다.
    static constexpr float MinContentWidth = 240;

    explicit SideDrawerArea(Allocator& allocator) noexcept : Element(allocator) {
    }

    // 왼쪽의 내용을 바꾼다. 오류: 다른 부모가 있으면 TryAddChild의 오류.
    Result<void> SetContent(const SharedPtr<Element>& content) noexcept;
    // 오른쪽 칸의 요소를 바꾼다. 비우면 칸이 없어진다. head는 그 위에 제 높이로 놓는 머리 줄이고
    // 없어도 된다. 실패하면 칸이 없다.
    Result<void> SetSide(const SharedPtr<Element>& side,
                         const SharedPtr<Element>& head = {}) noexcept;

    const SharedPtr<Element>& Side() const noexcept {
        return side_;
    }

    const SharedPtr<Element>& Head() const noexcept {
        return head_;
    }

    // 바라는 폭이다. 보이는 폭은 창의 크기에 맞춰 준다.
    void SetWidth(float width) noexcept;

    float Width() const noexcept {
        return width_;
    }

    void SetMinWidth(float width) noexcept;
    // 사용자가 끌어 바꾼 뒤 놓을 때 부른다.
    void SetOnWidthChanged(Delegate<void(float)>&& callback) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    bool HasSide() const noexcept;
    // 창의 크기에 맞춘 칸의 폭이다.
    float ShownWidth() const noexcept;
    // 창 좌표가 끄는 자리인지다. local은 이 요소의 좌표로 푼 것이다.
    bool IsOnEdge(Vec2 position, Vec2& local) const noexcept;
    bool IsResizedBy(PointerSource source, uint32 user, uint32 pointer) const noexcept;
    void SetHighlighted(bool highlighted) noexcept;
    void EndResize() noexcept;

    SharedPtr<Element> content_;
    SharedPtr<Element> side_;
    SharedPtr<Element> head_;
    Delegate<void(float)> widthChanged_;
    float width_ = DefaultWidth;
    float minWidth_ = DefaultMinWidth;
    float grab_ = 0;
    bool highlighted_ = false;
    bool resizing_ = false;
    // 누른 뒤 폭이 바뀌었는지다(누르기만 하면 알리지 않는다).
    bool resized_ = false;
    PointerSource resizeSource_ = PointerSource::Mouse;
    uint32 resizeUser_ = 0;
    uint32 resizePointer_ = 0;
};

} // namespace rocks::ui
