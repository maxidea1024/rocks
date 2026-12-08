#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Controls/ImageWidget.h>
#include <Core/Move.h>
#include <UiFramework/Controls/Image.h>

namespace rocks::ui {

Result<SharedPtr<Element>> ImageWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    return MakeWidgetElement<Image>(allocator);
}

Result<void> ImageWidget::SetImageSize(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < 0 || value.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    imageSize_ = value;
    if (auto live = CachedElement()) {
        ApplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> ImageWidget::SetTint(LinearColor tint) noexcept {
    if (!tint.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tint_ = tint;
    if (auto live = CachedElement()) {
        ApplyProperties(*live);
    }

    return Result<void>::Success();
}

Vec2 ImageWidget::ImageSize() const noexcept {
    return imageSize_;
}

Brush ImageWidget::GetBrush() const noexcept {
    auto result = brush_;
    result.imageSize = imageSize_;
    result.tint = tint_;
    return result;
}

LinearColor ImageWidget::Tint() const noexcept {
    return tint_;
}

void ImageWidget::ApplyProperties(Element& element) noexcept {
    auto& native = StaticElementCast<Image>(element);
    (void)native.SetBrush(GetBrush());
    // 요소도 소유를 함께 쥔다(렌더러가 죽은 brush 검사는 요소가 한다 — 41.12절 6항).
    if (materialBrush_) {
        native.SetMaterialBrush(materialBrush_);
    }
}

Result<void> ImageWidget::SetBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (materialBrush_ && brush.material != materialBrush_->Id()) {
        materialBrush_.Reset();
    }

    brush_ = brush;
    tint_ = brush.tint;
    return SetImageSize(brush.imageSize);
}

void ImageWidget::SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept {
    // null은 쥔 MaterialBrush의 머티리얼만 뗀다(정적 머티리얼은 그대로 — 41.12절 7항).
    if (brush) {
        brush_.material = brush->Id();
    } else if (materialBrush_) {
        brush_.material = NoUiMaterial;
    }

    materialBrush_ = Move(brush);
    if (auto live = CachedElement()) {
        auto& native = StaticElementCast<Image>(*live);
        // 요소가 쥔 것도 바꾼다(null이면 요소도 뗀다 — brush를 넣기 전에 놓아야 SetBrush가 옛 id를
        // 다시 붙이지 않는다).
        native.SetMaterialBrush(materialBrush_);
        ApplyProperties(*live);
    }
}

const SharedPtr<MaterialBrush>& ImageWidget::GetMaterialBrush() const noexcept {
    return materialBrush_;
}

SharedPtr<MaterialBrush> ImageWidget::AnimatedMaterial() const noexcept {
    return materialBrush_;
}

} // namespace rocks::ui
