#include "ReferenceViewerTreeRow.h"

#include "../AssetBrowserLog.h"
#include "ReferenceViewerPanel.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격과 아이콘 크기는 Asset Browser 폴더 트리 행과 같다.
constexpr float TreeRowGap = 4.0f;
constexpr Vec2 TreeRowIconSize{16, 16};
// 이름과 이음 종류 글 사이다(두 칸).
constexpr float TreeRowKindsGap = 2 * TreeRowGap;

Result<void> PlaceTreeCell(ui::Element& child, const ui::Geometry& row, float x,
                           Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ReferenceViewerTreeRow::ReferenceViewerTreeRow(Allocator& allocator,
                                               ReferenceViewerPanel& panel) noexcept
    : Element(allocator), allocator_(allocator), panel_(panel) {
}

ReferenceViewerTreeRow::~ReferenceViewerTreeRow() noexcept = default;

Result<void> ReferenceViewerTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto kinds = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !name || !kinds) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(TreeRowIconSize);
    const SharedPtr<ui::Element> parts[] = {expander.Value(), icon.Value(), name.Value(),
                                            kinds.Value()};
    for (const SharedPtr<ui::Element>& part : parts) {
        if (auto added = TryAddChild(part); !added) {
            return added;
        }
    }

    expander_ = expander.Value();
    icon_ = icon.Value();
    name_ = name.Value();
    kinds_ = kinds.Value();
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    kinds_->SetVisibility(ui::Visibility::HitTestInvisible);
    kinds_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> ReferenceViewerTreeRow::Bind(ui::TableItem item) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    const ReferenceViewerRow row = panel_.Model().Row(item.key);
    const ReferenceViewerRowLook look = panel_.LookOf(row);
    auto bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(look.icon, TreeRowIconSize, look.tint));
    if (bound) {
        bound =
            ui::BindPlainLabel(*name_, panel_.Shaper(), panel_.NameText(row), ui::NormalFontSize);
    }

    name_->SetColor(ui::ColorRef::FromTheme(look.nameColor));
    const bool hasKinds = row.edgeKinds != 0;
    kinds_->SetVisibility(hasKinds ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (bound && hasKinds) {
        bound = ui::BindPlainLabel(*kinds_, panel_.Shaper(), panel_.KindsText(row.edgeKinds),
                                   ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogAssetBrowser, "Reference Viewer row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

StringView ReferenceViewerTreeRow::NameShown() const noexcept {
    return name_ ? name_->GetText() : StringView{};
}

StringView ReferenceViewerTreeRow::KindsShown() const noexcept {
    return kinds_ && kinds_->GetVisibility() != ui::Visibility::Collapsed ? kinds_->GetText()
                                                                          : StringView{};
}

Vec2 ReferenceViewerTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, ReferenceViewerRowHeight};
}

Result<void> ReferenceViewerTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = TreeRowGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceTreeCell(*expander_, geometry, x, expanderSize);
    x += expanderSize.x + TreeRowGap;
    if (arranged) {
        arranged = PlaceTreeCell(*icon_, geometry, x, TreeRowIconSize);
    }

    x += TreeRowIconSize.x + TreeRowGap;
    // 이름은 제 폭(남은 폭 안), 이음 종류 글은 그 뒤 남은 폭이다.
    const float rest = geometry.size.x > x ? geometry.size.x - x : 0.0f;
    const Vec2 nameSize = name_->GetDesiredSize();
    const float nameWidth = nameSize.x < rest ? nameSize.x : rest;
    if (arranged) {
        arranged = PlaceTreeCell(*name_, geometry, x, {nameWidth, nameSize.y});
    }

    x += nameWidth + TreeRowKindsGap;
    if (arranged) {
        const float width = geometry.size.x > x ? geometry.size.x - x : 0.0f;
        arranged = PlaceTreeCell(*kinds_, geometry, x, {width, kinds_->GetDesiredSize().y});
    }

    return arranged;
}

} // namespace rocks::editor
