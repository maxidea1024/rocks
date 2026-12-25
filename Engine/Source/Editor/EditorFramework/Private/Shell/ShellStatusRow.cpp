#include "ShellStatusRow.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

float StatusRowWidthOf(const ui::Element* element) noexcept {
    return element != nullptr && element->GetVisibility() != ui::Visibility::Collapsed
               ? element->SlotDesiredSize().x
               : 0.0f;
}

} // namespace

ShellStatusRow::ShellStatusRow(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> ShellStatusRow::Initialize(InitArgs&& args) noexcept {
    if (status_ != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.status || !args.toolBar || !args.progress) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 그리기·탭 이동 순서는 왼쪽부터다.
    const SharedPtr<ui::Element>* parts[] = {&args.drawers, &args.status, &args.toolBar,
                                             &args.progress};
    for (const SharedPtr<ui::Element>* part : parts) {
        if (!*part) {
            continue;
        }

        if (auto added = TryAddChild(*part); !added) {
            return added;
        }
    }

    drawers_ = args.drawers.Get();
    status_ = args.status.Get();
    toolBar_ = args.toolBar.Get();
    progress_ = args.progress.Get();
    return Result<void>::Success();
}

Vec2 ShellStatusRow::ComputeDesiredSize(float) const noexcept {
    Vec2 size;
    for (usize index = 0; index < ChildCount(); ++index) {
        const ui::Element* child = ChildAt(index);
        if (child->GetVisibility() == ui::Visibility::Collapsed) {
            continue;
        }

        const Vec2 desired = child->SlotDesiredSize();
        size = {size.x + desired.x, math::Max(size.y, desired.y)};
    }

    return size;
}

Result<void> ShellStatusRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float drawers = StatusRowWidthOf(drawers_);
    const float free = math::Max(0.0f, geometry.size.x - drawers);
    const float progress = math::Min(StatusRowWidthOf(progress_), free);
    // 도구 막대는 다 들어갈 때만 자리를 받는다.
    const float desiredToolBar = StatusRowWidthOf(toolBar_);
    const float toolBar = progress + desiredToolBar <= free ? desiredToolBar : 0.0f;
    const struct {
        ui::Element* element;
        float width;
    } cells[] = {{drawers_, drawers},
                 {status_, math::Max(0.0f, free - toolBar - progress)},
                 {toolBar_, toolBar},
                 {progress_, progress}};
    // 오른쪽에서 왼쪽으로 쓰는 언어는 순서를 뒤집는다(가로 줄과 같다).
    const bool isRightToLeft = ComputeFlowDirection() == ui::FlowDirection::RightToLeft;
    float offset = 0.0f;
    for (const auto& cell : cells) {
        if (cell.element == nullptr || cell.element->GetVisibility() == ui::Visibility::Collapsed) {
            continue;
        }

        const float left = isRightToLeft ? geometry.size.x - offset - cell.width : offset;
        if (auto arranged = cell.element->ArrangeIfNeeded(geometry.MakeChild(
                {cell.width, geometry.size.y}, {1, 0, 0, 1, left, 0.0f}, {}, {}));
            !arranged) {
            return arranged;
        }

        offset += cell.width;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
