#pragma once

#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

// 손잡이 최소 길이(화소)다. 내용이 아주 길어도 잡을 수 있게 둔다(UE SScrollBarTrack MinThumbSize
// 35, SScrollBarTrack.cpp 13행 — ScrollView 막대도 같은 값을 쓴다).
inline constexpr float MinScrollThumbLength = 35.0f;

// 최소 길이가 차지할 수 있는 트랙의 비율이다. 트랙이 짧아도 손잡이를 끌 자리가 남는다.
inline constexpr float MaxMinimumThumbFraction = 0.5f;

// 길이 track인 트랙에 그릴 손잡이 길이다. fraction은 전체 내용에서 보이는 비율(0–1)이다. 트랙을
// 넘지 않는다(Docs/Design/UiToolkit 53.20절).
//
// 사용 예:
//   ScrollThumbLength(200, 0.5f);  // 100 — 비율대로다
//   ScrollThumbLength(200, 0.01f); // 35 — 최소 길이다
//   ScrollThumbLength(20, 0.1f);   // 10 — 짧은 트랙은 절반까지만 채운다
ROCKS_UIFRAMEWORK_API float ScrollThumbLength(float track, float fraction) noexcept;

// 원하는 크기의 길이 방향 기본값은 두께의 이 배수다.
inline constexpr float ScrollBarLengthFactor = 4.0f;

// 전체 내용 길이를 1로 두고 보이는 구간 [offset, offset + thumbSize]을 표시한다.
// 예를 들어 100행 중 25행을 보고 있다면 thumbSize는 0.25이고 마지막 페이지의 offset은 0.75다.
// SetState는 외부 스크롤 상태를 반영하며, 사용자 조작만 onScrolled를 발생시킨다.
class ROCKS_UIFRAMEWORK_API ScrollBar final : public Frame {
    ROCKS_UI_ELEMENT(ScrollBar, Frame)

public:
    AccessibleRole GetAccessibleRole() const noexcept override;
    // 스크롤한 비율(0–100)이다. 넘치지 않으면 읽기 전용 0이다.
    Result<void> GetAccessibleValue(AccessibleValue& value) const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    struct Args {
        float offset = 0;
        float thumbSize = 1;
        bool horizontal = false;
        // 손잡이 tint다(기본 흰색은 스타일 색 그대로).
        Bindable<LinearColor> color{LinearColor{1, 1, 1, 1}};
        Delegate<void(float)> onScrolled{};
        ElementArgs common{};
    };

    Result<void> Construct(Args&& args) noexcept;
    explicit ScrollBar(Allocator& allocator) noexcept;
    Result<void> SetState(float offset, float thumbSize) noexcept;
    void SetHorizontal(bool horizontal) noexcept;
    float Offset() const noexcept;
    float ThumbSize() const noexcept;
    void SetOnScrolled(Delegate<void(float)>&& callback) noexcept;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    // 손잡이·트랙 모양이다(UE FScrollBarStyle — 기본 "Scrollbar"). 올림·끌기 상태가 있다.
    // 명시 스타일이다. 부르지 않으면 활성 앱 스타일의 "Scrollbar"(없으면
    // DefaultScrollBarStyle)다(20.11절).
    Result<void> SetStyle(const ScrollBarStyle& style) noexcept;
    const ScrollBarStyle& GetStyle() const noexcept;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;

private:
    // 스타일을 바꾼다(명시 표시는 건드리지 않는다).
    Result<void> ApplyStyle(const ScrollBarStyle& style) noexcept;
    void ApplyStyles(const UiHostServices& host) noexcept override;
    bool styleExplicit_ = false;
    float ThumbLength(float track) const noexcept;
    float ThumbStart(float track, float thumb) const noexcept;
    void ScrollTo(float offset) noexcept;
    float offset_ = 0;
    float thumbSize_ = 1;
    bool horizontal_ = false;
    bool dragging_ = false;
    float grabOffset_ = 0;
    PointerSource source_ = PointerSource::Mouse;
    uint32 user_ = 0, pointer_ = 0;
    Delegate<void(float)> scrolled_;
    void UpdateDesiredSize() noexcept;
    void SetDragging(bool dragging) noexcept;
    ScrollBarStyle style_ = DefaultScrollBarStyle();
    uint32 hoverCount_ = 0;
};

} // namespace rocks::ui
