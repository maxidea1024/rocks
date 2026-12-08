#pragma once

#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

struct ColorPickerStyle;

// 색 끌기 장식 값이다(UE FColorDragDrop::GetDefaultDecorator — 견본 22×22, MultipleValuesBackground
// 테두리 1). 견본 반경과 바탕은 색 부품 스타일(themeSwatchRadius — 기본 4)이다. 지울 곳 위에서는
// 흐리게(UE MarkForDelete — 불투명도 0.4) 그린다.
inline constexpr float ColorDragSwatchSize = 22.0f;
inline constexpr float ColorDragSwatchBorder = 1.0f;
inline constexpr float ColorDragMarkedOpacity = 0.4f;

// 색 하나를 끄는 연산이다(Docs/Design/UiToolkit 29.6절 — UE FColorDragDrop). 값은 HSV이고 테마
// 색이면 레이블도 싣는다(Rocks는 옮겨도 레이블을 지킨다). 장식은 견본이고 커서 가운데에 놓는다(UE
// OnDragged가 장식 창을 커서 − 크기/2로 옮긴다). 놓을 곳은 DragOperationCast로 받는다.
// 끝 통지(SetOnDropped)로 원천이 취소를 되돌린다.
//
// 사용 예(원천 — 테마 막대):
//   auto op = SharedPtr<ColorDragOperation>::TryMake(allocator, allocator);
//   (void)op.Value()->Initialize({.hsv = hsv, .label = label});
//   op.Value()->SetOnDropped(Delegate<void(DragEndReason)>::CreateLambda(...));
//   return {.handled = true, .beginDrag = op.Value()};
class ROCKS_TOOLELEMENTS_API ColorDragOperation final : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(ColorDragOperation, DragOperation)

public:
    struct Args {
        LinearColor hsv{0, 0, 1, 1};
        StringView label{};
        // 견본 알파 배경·분할 표시다(UE bUseAlpha).
        bool useAlpha = true;
        // sRGB 미리보기다(견본 표시만).
        bool srgbPreview = false;
        // 장식 바탕(multipleValuesBackground)·견본 반경(themeSwatchRadius)을 읽을 색 부품
        // 스타일이다 (Docs/Design/UiToolkit 42.7절 UWS4b2 — 장식은 앱 밖 창에 그려 활성 항목을 찾을
        // 수 없으므로 원천이 넘긴다). null이면 DefaultColorPickerStyle()이다. Initialize가 두 값만
        // 복사한다.
        const ColorPickerStyle* style = nullptr;
    };

    explicit ColorDragOperation(Allocator& allocator) noexcept;

    // 값을 정한다. 색이 유한하지 않으면 InvalidArgument, 레이블 복사 실패는 그 오류다.
    Result<void> Initialize(const Args& args) noexcept;
    LinearColor Hsv() const noexcept;
    StringView Label() const noexcept;
    // 놓으면 지워지는 곳 위인지다(장식을 흐리게 — 놓을 곳이 Enter·Leave에서 정한다).
    void SetMarkedForDelete(bool marked) noexcept;
    bool IsMarkedForDelete() const noexcept;
    // 끝에 부를 콜백이다(빈 delegate면 뗀다). 원천이 소멸하기 전에 떼야 한다.
    void SetOnDropped(Delegate<void(DragEndReason)>&& callback) noexcept;

    void OnDropped(DragEndReason reason, const DragEvent* event) noexcept override;
    Result<SharedPtr<Element>> MakeDecorator(Allocator& allocator) noexcept override;
    Vec2 DecoratorOffset() const noexcept override;

private:
    void ApplyMark() noexcept;

    LinearColor hsv_{0, 0, 1, 1};
    String label_;
    bool useAlpha_ = true;
    bool srgbPreview_ = false;
    bool marked_ = false;
    StyleBrush background_{};
    float swatchRadius_ = 0;
    WeakPtr<Element> decorator_;
    Delegate<void(DragEndReason)> dropped_;
};

} // namespace rocks::ui
