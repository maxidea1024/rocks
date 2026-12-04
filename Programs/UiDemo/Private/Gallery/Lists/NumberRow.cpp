#include "NumberRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

namespace {

// 행 안 왼쪽 여백과 화살표·글자 사이다.
constexpr float NumberRowGap = 4.0f;

} // namespace

NumberRow::NumberRow(Allocator& allocator, GalleryContext& context, bool tree) noexcept
    : Element(allocator), allocator_(allocator), context_(context), tree_(tree) {
}

Result<void> NumberRow::Initialize() noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto label = MakeText(context_, {});
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    if (tree_) {
        auto expander = SharedPtr<ExpanderArrow>::TryMake(allocator_, allocator_);
        if (!expander) {
            return Result<void>::Failure(expander.Error());
        }

        if (auto added = TryAddChild(expander.Value()); !added) {
            return added;
        }

        expander_ = expander.Value();
    }

    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    label_ = label.Value();
    label_->SetVisibility(Visibility::HitTestInvisible);
    return Result<void>::Success();
}

Result<void> NumberRow::Bind(TableItem item, int32 value) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    key_ = item.key;
    if (expander_) {
        expander_->Bind(item);
    }

    StringBuilder<> text(allocator_);
    if (auto written = text.TryAppendFormat("{}", value); !written) {
        return written;
    }

    auto set = context_.text.SetText(*label_, text.View(), NormalFont);
    InvalidateLayout();
    return set;
}

uint64 NumberRow::Key() const noexcept {
    return key_;
}

Vec2 NumberRow::ComputeDesiredSize(float) const noexcept {
    return {0, NumberRowHeight};
}

Result<void> NumberRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!label_) {
        return Result<void>::Success();
    }

    float x = NumberRowGap;
    Result<void> arranged = Result<void>::Success();
    if (expander_) {
        const Vec2 size = expander_->ComputeDesiredSize(1);
        arranged = expander_->ArrangeIfNeeded(
            geometry.MakeChild({size.x, geometry.size.y}, {1, 0, 0, 1, x, 0}, {}, {}));
        x += size.x + NumberRowGap;
    }

    if (arranged) {
        const Vec2 text = label_->GetDesiredSize();
        const float width = math::Max(0.0f, geometry.size.x - x);
        arranged = label_->ArrangeIfNeeded(geometry.MakeChild(
            {width, text.y}, {1, 0, 0, 1, x, (geometry.size.y - text.y) * 0.5f}, {}, {}));
    }

    return arranged;
}

} // namespace rocks::ui::gallery
