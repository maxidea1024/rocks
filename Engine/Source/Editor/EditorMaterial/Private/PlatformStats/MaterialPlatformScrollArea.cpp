#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformScrollArea.h"

#include <Core/Delegate.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::editor {

MaterialPlatformScrollArea::MaterialPlatformScrollArea(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

MaterialPlatformScrollArea::~MaterialPlatformScrollArea() noexcept {
    // 막대가 이 영역보다 오래 살아도 부르지 않는다.
    if (bar_) {
        bar_->SetOnScrolled({});
    }
}

Result<void>
MaterialPlatformScrollArea::Initialize(const SharedPtr<ui::Element>& table,
                                       const SharedPtr<ui::ScrollView>& rows) noexcept {
    if (sideways_ || !table || !rows) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto sideways = SharedPtr<ui::ScrollView>::TryMake(allocator_, allocator_,
                                                       ui::StackDirection::Horizontal);
    auto bar = SharedPtr<ui::ScrollBar>::TryMake(allocator_, allocator_);
    if (!sideways || !bar) {
        return Result<void>::Failure(!sideways ? sideways.Error() : bar.Error());
    }

    Result<void> added = sideways.Value()->TryAddChild(table);
    if (added) {
        added = TryAddChild(sideways.Value());
    }

    if (added) {
        added = TryAddChild(bar.Value());
    }

    if (!added) {
        return added;
    }

    sideways_ = Move(sideways.Value());
    bar_ = Move(bar.Value());
    rows_ = rows;
    // 세로 휠은 안쪽의 행 목록이 받는다.
    sideways_->SetWheelPolicy(ui::ConsumeMouseWheel::Never);
    rows_->SetShowScrollbar(false);
    bar_->SetVisibility(ui::Visibility::Collapsed);
    bar_->SetOnScrolled(Delegate<void(float)>::CreateLambda([this](float offset) noexcept {
        const float content = rows_->GetGeometry().size.y + rows_->GetMaxScrollOffset();
        (void)rows_->SetScrollOffset(offset * content);
    }));
    return Result<void>::Success();
}

Vec2 MaterialPlatformScrollArea::ComputeDesiredSize(float) const noexcept {
    return sideways_ ? sideways_->GetDesiredSize() : Vec2{};
}

Result<void> MaterialPlatformScrollArea::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!sideways_) {
        return Result<void>::Success();
    }

    // 앞 배치의 막대로 놓아 보고, 넘침이 달라졌으면 한 번 더 놓는다.
    const float thickness = bar_->GetStyle().thickness;
    Vec2 size = geometry.size;
    for (bool isAgain = false;; isAgain = true) {
        size.x = math::Max(0.0f, geometry.size.x - (overflows_ ? thickness : 0.0f));
        auto placed =
            sideways_->ArrangeIfNeeded(GetGeometry().MakeChild(size, {1, 0, 0, 1, 0, 0}, {}, {}));
        if (!placed) {
            return placed;
        }

        const bool overflows = rows_->GetMaxScrollOffset() > 0;
        if (overflows == overflows_ || isAgain) {
            break;
        }

        overflows_ = overflows;
    }

    bar_->SetVisibility(overflows_ ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    if (!overflows_) {
        return Result<void>::Success();
    }

    if (auto set = bar_->SetState(rows_->GetViewOffsetFraction(), rows_->GetViewFraction()); !set) {
        return set;
    }

    // 막대는 행 옆에만 선다. 머리와 가로 막대의 옆은 비운다.
    ui::AffineTransform2D inverse;
    if (!GetGeometry().layout.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec2 rows = inverse.Compose(rows_->GetGeometry().layout).Apply({0, 0});
    return bar_->ArrangeIfNeeded(GetGeometry().MakeChild(
        {thickness, rows_->GetGeometry().size.y}, {1, 0, 0, 1, size.x, rows.y}, {}, {}));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
