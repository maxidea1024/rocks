#include <Core/Math/MathUtility.h>
#include <ToolElements/Drawers/BarSection.h>

namespace rocks::ui {

namespace {

// 배치 반올림으로 생기는 폭 차이는 잘림으로 보지 않는다(논리 픽셀).
constexpr float BarSectionClipTolerance = 0.5f;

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

    if (!args.content || !IsValidMargin(args.margin) || !IsValidMargin(args.padding) ||
        !math::IsFinite(args.minVisibleContentWidth) || args.minVisibleContentWidth < 0.0f) {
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
    horizontalInset_ = args.margin.x + args.margin.z + args.padding.x + args.padding.z;
    minVisibleContentWidth_ = args.minVisibleContentWidth;
    SetContentAlignment(StackAlignment::Fill, args.verticalAlignment);
    return TryAddChild(args.content);
}

bool BarSection::IsEmptySection() const noexcept {
    const Element* content = ChildAt(0);
    return content == nullptr || content->GetVisibility() == Visibility::Collapsed ||
           content->SlotDesiredSize().x <= 0.0f;
}

Result<void> BarSection::Arrange(const Geometry& geometry) noexcept {
    const float needed = math::Min(minVisibleContentWidth_, GetDesiredSize().x - horizontalInset_);
    const bool hides = geometry.size.x - horizontalInset_ + BarSectionClipTolerance < needed;
    if (hides != hidesContent_) {
        hidesContent_ = hides;
        // 그리는 자식 목록이 바뀐다.
        InvalidatePaintPlan();
        NoteInputPathChanged();
    }

    return Frame::Arrange(geometry);
}

Span<const SharedPtr<Element>> BarSection::PaintChildren() const noexcept {
    // hit test도 기본이 이 목록이라 보이지 않는 내용은 누름도 받지 않는다.
    return hidesContent_ ? Span<const SharedPtr<Element>>() : Frame::PaintChildren();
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
