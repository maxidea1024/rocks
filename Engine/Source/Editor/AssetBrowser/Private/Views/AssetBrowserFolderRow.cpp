#include "AssetBrowserFolderRow.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 들여쓰기·화살표는 ExpanderArrow(UE 10·16)다. 칸 사이 간격과 아이콘 크기는 견본과 같다.
constexpr float FolderRowGap = 4.0f;
constexpr Vec2 FolderIconSize{16, 16};

Result<void> PlaceFolderCell(ui::Element& child, const ui::Geometry& row, float x,
                             Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

AssetBrowserFolderRow::AssetBrowserFolderRow(Allocator& allocator, AssetBrowserView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

AssetBrowserFolderRow::~AssetBrowserFolderRow() noexcept = default;

Result<void> AssetBrowserFolderRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(FolderIconSize);
    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    icon_ = icon.Value();
    name_ = name.Value();
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    name_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> AssetBrowserFolderRow::Bind(ui::TableItem item) noexcept {
    const bool all = item.key == AssetBrowserAllViewKey;
    const uint32 folder = all ? AssetBrowserNoFolder : view_.Model().FindFolderByViewKey(item.key);
    if (!initialized_ || (!all && folder == AssetBrowserNoFolder)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    hint_.Reset(*this);
    const bool expanded = item.hasChildren && item.expanded;
    expander_->Bind(item);
    auto bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(
        expanded ? AssetFolderOpenIcon : AssetFolderIcon, FolderIconSize, AssetFolderTint));
    if (bound) {
        bound = ui::BindPlainLabel(*name_, view_.Shaper(), view_.FolderText(folder),
                                   ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogAssetBrowser, "Asset Browser folder row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void AssetBrowserFolderRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

uint64 AssetBrowserFolderRow::Key() const noexcept {
    return item_.key;
}

Vec2 AssetBrowserFolderRow::ComputeDesiredSize(float) const noexcept {
    return {0, AssetBrowserFolderRowHeight};
}

Result<void> AssetBrowserFolderRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = FolderRowGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceFolderCell(*expander_, geometry, x, expanderSize);
    x += expanderSize.x + FolderRowGap;
    if (arranged) {
        arranged = PlaceFolderCell(*icon_, geometry, x, FolderIconSize);
    }

    x += FolderIconSize.x + FolderRowGap;
    if (arranged) {
        const float width = geometry.size.x > x ? geometry.size.x - x : 0.0f;
        arranged = PlaceFolderCell(*name_, geometry, x, {width, name_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> AssetBrowserFolderRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (!selected_) {
        return Result<void>::Success();
    }

    const ui::StyleBrush brush = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

ui::DragOverReply AssetBrowserFolderRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, view_.DragOverFolder(item_.key, event));
}

void AssetBrowserFolderRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    view_.LeaveFolder(event);
}

bool AssetBrowserFolderRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return view_.DropOnFolder(item_.key, event);
}

Result<void> AssetBrowserFolderRow::OnPaintOverlay(ui::PaintList& list,
                                                   int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void AssetBrowserFolderRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

} // namespace rocks::editor
