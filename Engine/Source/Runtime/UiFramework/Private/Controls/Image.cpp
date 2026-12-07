#include <UiFramework/Controls/Image.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogImage{"UiFramework.Image"};

} // namespace

Image::Image(Allocator& allocator) noexcept : Element(allocator) {
    brush_.mode = BrushMode::None;
    SetVisibility(Visibility::SelfHitTestInvisible);
}

Result<void> Image::SetBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (materialBrush_ && brush.material != materialBrush_->Id()) {
        materialBrush_.Reset();
    }

    if (brush_ == brush) {
        return Result<void>::Success();
    }

    const Vec2 previous = ComputeDesiredSize(1);
    brush_ = brush;
    if (previous != ComputeDesiredSize(1)) {
        InvalidateLayout();
    } else {
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void Image::SetMaterialBrush(SharedPtr<MaterialBrush> brush) noexcept {
    // 같은 brush면 아무것도 하지 않는다(죽은 렌더러 경고를 다시 찍지 않는다).
    if (brush.Get() == materialBrush_.Get()) {
        return;
    }

    // null은 쥔 MaterialBrush의 머티리얼만 뗀다(정적 머티리얼은 그대로 — 41.12절 7항).
    const bool held = static_cast<bool>(materialBrush_);
    const UiMaterialId material = brush ? brush->Id() : (held ? NoUiMaterial : brush_.material);
    materialBrush_ = Move(brush);
    deadBrushReported_ = false;
    if (brush_.material != material) {
        brush_.material = material;
        InvalidatePaint();
    }
}

Result<void> Image::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

Vec2 Image::ComputeDesiredSize(float) const noexcept {
    return brush_.mode == BrushMode::None ? Vec2{} : brush_.imageSize;
}

Result<void> Image::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 렌더러가 죽은 brush의 id는 새 렌더러에서 다른 머티리얼일 수 있다 — material 없이 그린다
    // (41.12절 6항).
    if (materialBrush_ && !materialBrush_->IsRendererAlive()) {
        if (!deadBrushReported_) {
            deadBrushReported_ = true;
            Log::Warning(LogImage,
                         "Image material brush {Index}:{Generation} belongs to a destroyed "
                         "renderer; drawing without the material until a new brush is set",
                         materialBrush_->Id().index, materialBrush_->Id().generation);
        }

        Brush detached = brush_;
        detached.material = NoUiMaterial;
        return list.TryAddBrush(GetGeometry(), detached, LinearColor(1, 1, 1, 1), layer);
    }

    return list.TryAddBrush(GetGeometry(), brush_, LinearColor(1, 1, 1, 1), layer);
}

AccessibleRole Image::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

} // namespace rocks::ui
