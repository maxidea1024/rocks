#include <Core/Math/MathUtility.h>
#include <ToolElements/Drawers/BarSection.h>

namespace rocks::ui {

namespace {

bool IsValidMargin(Vec4 value) noexcept {
    return value.IsFinite() && value.x >= 0 && value.y >= 0 && value.z >= 0 && value.w >= 0;
}

} // namespace

BarSection::BarSection(Allocator& allocator) noexcept : Frame(allocator) {
}

Result<void> BarSection::Initialize(InitArgs&& args) noexcept {
    if (ChildCount() != 0) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.content || !IsValidMargin(args.margin) || !IsValidMargin(args.padding)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto styled = SetStyleBrush(args.background); !styled) {
        return styled;
    }

    // 내용은 두 여백을 더한 안쪽에 놓고, 바탕은 그릴 때 바깥 여백만큼 줄인다.
    if (auto padded = SetPadding(args.margin + args.padding); !padded) {
        return padded;
    }

    margin_ = args.margin;
    SetContentAlignment(StackAlignment::Fill, args.verticalAlignment);
    return TryAddChild(args.content);
}

bool BarSection::IsEmptySection() const noexcept {
    const Element* content = ChildAt(0);
    return content == nullptr || content->GetVisibility() == Visibility::Collapsed ||
           content->SlotDesiredSize().x <= 0.0f;
}

Vec2 BarSection::ComputeDesiredSize(float scale) const noexcept {
    return IsEmptySection() ? Vec2{} : Frame::ComputeDesiredSize(scale);
}

Vec2 BarSection::MeasureForWidth(float width) noexcept {
    return IsEmptySection() ? Vec2{} : Frame::MeasureForWidth(width);
}

Result<void> BarSection::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Vec2 size(geometry.size.x - margin_.x - margin_.z,
                    geometry.size.y - margin_.y - margin_.w);
    if (IsEmptySection() || size.x <= 0.0f || size.y <= 0.0f || !GetStyleBrush()) {
        return Result<void>::Success();
    }

    const AffineTransform2D offset{1, 0, 0, 1, margin_.x, margin_.y};
    return list.TryAddBrush(geometry.MakeChild(size, offset, {}, {}),
                            GetStyleBrush()->Resolve(list.Theme(), list.ColorContext()), GetColor(),
                            layer);
}

} // namespace rocks::ui
