#pragma once

#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

class Image;
class StackPanel;
class TextLabel;
class TextShaper;

// 끌기 장식 아이콘 크기다(UE FDecoratedDragDropOp — 아이콘 16). 아이콘 칸 여백 3은 테마 키
// "DragDecorator.IconGap"이다(Docs/Design/UiToolkit 42.7절).
inline constexpr Vec2 DragDecoratorIconSize{16, 16};

// 기본 끌기 장식이다(Docs/Design/UiToolkit 29.4절 — UE FDecoratedDragDropOp의 기본 모양): 메뉴
// 테두리 바탕 위에 아이콘 + 글자다. 장식은 판정을 스스로 알지 못한다 — 끌기 연산이 MakeDecorator로
// 만들고, 놓을 곳 판정(Accept·Reject)과 수정키에 따라 SetIcon·SetText로 바꾼다(UE
// FDecoratedDragDropOp::SetToolTip과 같다. 예: 받는 곳 위는 확인 아이콘 + "Move", Ctrl이면 "Copy").
//
// 사용 예(연산):
//   auto decorator = SharedPtr<DragDecorator>::TryMake(allocator, allocator, shaper);
//   (void)decorator.Value()->Initialize(
//       {.text = Loc("Drag.Move", "Move"), .icon = icons::MenuCheck, .fontSize = 13});
class ROCKS_UIFRAMEWORK_API DragDecorator final : public Frame {
    ROCKS_UI_ELEMENT(DragDecorator, Frame)

public:
    struct Args {
        // 창의 언어를 따른다(비우면 빈 글자).
        Text text{};
        // 비우면 아이콘 자리가 없다.
        Optional<VectorImageKey> icon{};
        float fontSize = 0;
    };

    DragDecorator(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;

    // 자식을 만든다. 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 양의 유한수가
    // 아니면 InvalidArgument, 만들기 실패는 그 오류다.
    Result<void> Initialize(const Args& args) noexcept;
    // 글자를 바꾼다(레이블에 묶는다 — 같은 문구면 다시 셰이핑하지 않는다). Initialize 전이면
    // NotReady다.
    Result<void> SetText(const Text& text) noexcept;
    // 지금 보이는(푼) 글자다.
    StringView GetText() const noexcept;
    // 아이콘을 바꾼다(비우면 접는다). Initialize 전이면 NotReady다.
    Result<void> SetIcon(Optional<VectorImageKey> icon) noexcept;
    Optional<VectorImageKey> GetIcon() const noexcept;

protected:
    // 바탕(활성 "ComboButton" 메뉴 테두리)과 아이콘 칸 여백을 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    SharedPtr<Image> icon_;
    SharedPtr<StackPanel> row_;
    SharedPtr<TextLabel> label_;
    Optional<VectorImageKey> iconKey_{};
};

} // namespace rocks::ui
