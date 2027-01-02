#include <SkeletonView/SkeletonBonePickerRow.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <SkeletonView/SkeletonNameHighlight.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_bone_picker_row_file {

namespace {

constexpr float CellGap = 4.0f;

} // namespace

} // namespace skeleton_bone_picker_row_file

using namespace skeleton_bone_picker_row_file;

SkeletonBonePickerRow::SkeletonBonePickerRow(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonBonePickerRow::~SkeletonBonePickerRow() noexcept = default;

Result<void> SkeletonBonePickerRow::Initialize() noexcept {
    if (expander_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !name) {
        return Result<void>::Failure(!expander ? expander.Error() : name.Error());
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        expander_ = Move(expander.Value());
        name_ = Move(name.Value());
        name_->SetVisibility(ui::Visibility::HitTestInvisible);
        name_->SetClipping(ui::ElementClipping::OnDemand);
    }

    return ready;
}

Result<void> SkeletonBonePickerRow::Bind(const ui::TableItem& item, StringView name,
                                         StringView search,
                                         const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (!expander_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    InvalidateLayout();
    auto bound = ui::BindPlainLabel(*name_, shaper, Text::FromValue(name), ui::NormalFontSize);
    return bound ? HighlightSkeletonName(allocator_, *name_, name, name, search) : Move(bound);
}

ui::TextLabel* SkeletonBonePickerRow::Name() const noexcept {
    return name_.Get();
}

Vec2 SkeletonBonePickerRow::ComputeDesiredSize(float) const noexcept {
    return {0, SkeletonBonePickerRowHeight};
}

Result<void> SkeletonBonePickerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    const float arrow = expander_->ComputeDesiredSize(1).x;
    auto placed = expander_->ArrangeIfNeeded(
        geometry.MakeChild({arrow, geometry.size.y}, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!placed) {
        return placed;
    }

    const float x = arrow + CellGap;
    const Vec2 text = name_->GetDesiredSize();
    const float width = math::Min(text.x, math::Max(0.0f, geometry.size.x - CellGap - x));
    return name_->ArrangeIfNeeded(geometry.MakeChild(
        {width, text.y}, {1, 0, 0, 1, x, (geometry.size.y - text.y) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
