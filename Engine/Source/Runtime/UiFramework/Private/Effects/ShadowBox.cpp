#include <UiFramework/Effects/ShadowBox.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

Result<void> ShadowBox::Construct(Args&& args) noexcept {
    auto attached = SetShadow(args.shadow);
    if (attached) {
        attached = SetCornerRadius(args.cornerRadius);
    }

    if (attached) {
        attached = SetShape(args.shape);
    }

    if (attached) {
        attached = args.content.AttachTo(*this);
    }

    return attached;
}

ShadowBox::ShadowBox(Allocator& allocator) noexcept : SizeBox(allocator) {
}

Result<void> ShadowBox::SetShadow(const BoxShadow& shadow) noexcept {
    if (!shadow.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (shadow_ != shadow) {
        shadow_ = shadow;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

const BoxShadow& ShadowBox::GetShadow() const noexcept {
    return shadow_;
}

Result<void> ShadowBox::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cornerRadius_ != corners) {
        cornerRadius_ = corners;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

Vec4 ShadowBox::GetCornerRadius() const noexcept {
    return cornerRadius_;
}

Result<void> ShadowBox::SetShape(ShadowShape shape) noexcept {
    // 자식 알파를 따르는 그림자는 SH-SHAPE 몫이다(조용히 상자로 바꾸지 않는다).
    if (shape != ShadowShape::Box) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    shape_ = shape;
    return Result<void>::Success();
}

ShadowShape ShadowBox::GetShape() const noexcept {
    return shape_;
}

Result<void> ShadowBox::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!shadow_.IsVisible()) {
        return Result<void>::Success();
    }

    return list.TryAddBoxShadow(GetGeometry(), cornerRadius_,
                                shadow_.Resolve(list.Theme(), list.ColorContext()), layer);
}

} // namespace rocks::ui
