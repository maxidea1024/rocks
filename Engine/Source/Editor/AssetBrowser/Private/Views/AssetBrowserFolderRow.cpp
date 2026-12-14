#include "AssetBrowserFolderRow.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserClipboard.h"
#include "../Model/AssetBrowserModel.h"
#include "../Model/AssetBrowserViewEntry.h"
#include "AssetBrowserRowHost.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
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

AssetBrowserFolderRow::AssetBrowserFolderRow(Allocator& allocator,
                                             AssetBrowserRowHost& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

AssetBrowserFolderRow::~AssetBrowserFolderRow() noexcept = default;

Result<void> AssetBrowserFolderRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, view_.Shaper(),
                                                           AssetBrowserClipboard());
    if (!expander || !icon || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(FolderIconSize);
    AssetBrowserFolderRow* self = this;
    // 검사·확정은 자산 보기 이름 편집과 같은 본체 함수다(폴더 viewKey는 두 보기에서 같다).
    auto ready = name.Value()->Initialize(
        {.text = {},
         .fontSize = ui::NormalFontSize,
         .readOnly = true,
         .delayedLeftClickEntersEditMode = false,
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->view_.ValidateName(self->Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [self](StringView text, ui::TextCommitReason reason) noexcept {
                 self->view_.CommitRename(self->Key(), text, reason);
             }),
         .onExitEditingMode = Delegate<void()>::CreateLambda([self]() noexcept {
             self->name_->SetReadOnly(true);
             self->name_->SetVisibility(ui::Visibility::HitTestInvisible);
         })});
    if (ready) {
        ready = TryAddChild(expander.Value());
    }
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

    // 다른 항목에 다시 묶이면 앞 항목의 편집은 버린다(확정 콜백 없음 — 본체가 끊긴 편집을 다시
    // 연다, 36.3절 1). 같은 항목이면 입력을 그대로 둔다.
    if (name_->IsInEditMode() && item.key != item_.key) {
        name_->CancelEditMode();
    }

    item_ = item;
    hint_.Reset(*this);
    const bool expanded = item.hasChildren && item.expanded;
    expander_->Bind(item);
    auto bound = icon_->SetStyleBrush(ui::StyleBrush::Svg(
        expanded ? AssetFolderOpenIcon : AssetFolderIcon, FolderIconSize, AssetFolderTint));
    if (bound && !name_->IsInEditMode()) {
        bound = name_->SetText(view_.FolderLabel(folder));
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

void AssetBrowserFolderRow::BeginEditing(uint32 user) noexcept {
    if (!name_) {
        return;
    }

    name_->SetVisibility(ui::Visibility::Visible);
    name_->SetReadOnly(false);
    name_->EnterEditingMode(user);
}

ui::InlineEditableText* AssetBrowserFolderRow::NameEditor() const noexcept {
    return name_.Get();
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
        arranged = PlaceFolderCell(*name_, geometry, x, {width, geometry.size.y});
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
