#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <ToolElements/Colors/ColorDragOperation.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

ColorDragOperation::ColorDragOperation(Allocator& allocator) noexcept : label_(allocator) {
}

Result<void> ColorDragOperation::Initialize(const Args& args) noexcept {
    if (!args.hsv.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto copied = label_.TryAssign(args.label);
    if (!copied) {
        return copied;
    }

    const ColorPickerStyle& look = args.style ? *args.style : DefaultColorPickerStyle();
    background_ = look.multipleValuesBackground;
    swatchRadius_ = look.themeSwatchRadius;
    hsv_ = args.hsv;
    useAlpha_ = args.useAlpha;
    srgbPreview_ = args.srgbPreview;
    return Result<void>::Success();
}

LinearColor ColorDragOperation::Hsv() const noexcept {
    return hsv_;
}

StringView ColorDragOperation::Label() const noexcept {
    return label_.View();
}

void ColorDragOperation::SetMarkedForDelete(bool marked) noexcept {
    if (marked_ != marked) {
        marked_ = marked;
        ApplyMark();
    }
}

bool ColorDragOperation::IsMarkedForDelete() const noexcept {
    return marked_;
}

void ColorDragOperation::SetOnDropped(Delegate<void(DragEndReason)>&& callback) noexcept {
    dropped_ = Move(callback);
}

void ColorDragOperation::OnDropped(DragEndReason reason, const DragEvent*) noexcept {
    // 콜백이 연산을 놓아도 끝까지 부를 수 있게 지역으로 옮긴다.
    Delegate<void(DragEndReason)> dropped = Move(dropped_);
    dropped.ExecuteIfBound(reason);
}

void ColorDragOperation::ApplyMark() noexcept {
    if (auto decorator = decorator_.Lock()) {
        (void)decorator->SetRenderOpacity(marked_ ? ColorDragMarkedOpacity : 1.0f);
    }
}

Result<SharedPtr<Element>> ColorDragOperation::MakeDecorator(Allocator& allocator) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto swatch = SharedPtr<ColorBlock>::TryMake(allocator, allocator);
    if (!frame || !swatch) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
    }

    ColorBlock& block = *swatch.Value();
    block.SetColorIsHsv(true);
    block.SetShowAlphaBackground(useAlpha_);
    block.SetAlphaMode(useAlpha_ ? ColorBlockAlphaMode::SeparateReverse
                                 : ColorBlockAlphaMode::Ignore);
    block.SetUseSrgb(srgbPreview_);
    auto built = block.SetColor(hsv_);
    if (built) {
        built = block.SetSize({ColorDragSwatchSize, ColorDragSwatchSize});
    }

    if (built) {
        built = block.SetCornerRadius({swatchRadius_, swatchRadius_, swatchRadius_, swatchRadius_});
    }

    if (built) {
        built = frame.Value()->SetStyleBrush(background_);
    }

    if (built) {
        built = frame.Value()->SetPadding({ColorDragSwatchBorder, ColorDragSwatchBorder,
                                           ColorDragSwatchBorder, ColorDragSwatchBorder});
    }

    if (built) {
        built = frame.Value()->TryAddChild(swatch.Value());
    }

    if (!built) {
        return Result<SharedPtr<Element>>::Failure(built.Error());
    }

    decorator_ = WeakPtr<Element>(frame.Value());
    ApplyMark();
    return Result<SharedPtr<Element>>::Success(frame.Value());
}

Vec2 ColorDragOperation::DecoratorOffset() const noexcept {
    // 커서 가운데다(UE OnDragged — 커서 − 크기/2).
    const float half = (ColorDragSwatchSize + ColorDragSwatchBorder * 2) * 0.5f;
    return {-half, -half};
}

} // namespace rocks::ui
