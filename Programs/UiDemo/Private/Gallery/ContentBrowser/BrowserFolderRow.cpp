#include "BrowserFolderRow.h"

#include "BrowserView.h"

#include <UiCore/DragEvent.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogBrowserFolderRow{"UiDemo.ContentBrowser"};
// 들여쓰기·화살표는 ExpanderArrow(UE 10·16)다.
constexpr float FolderRowGap = 4.0f;
constexpr Vec2 FolderIconSize{16, 16};
constexpr VectorImageKey FolderOpenIcon = VectorImageKey::FromPath("UiDemo/Browser/FolderOpen");

Result<void> PlaceFolderCell(Element& child, const Geometry& row, float x, Vec2 size) noexcept {
    if (child.GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

BrowserFolderRow::BrowserFolderRow(Allocator& allocator, BrowserView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

BrowserFolderRow::~BrowserFolderRow() noexcept = default;

Result<void> BrowserFolderRow::Initialize(GalleryContext& context) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto name = MakeText(context, {});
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

    context_ = &context;
    expander_ = expander.Value();
    icon_ = icon.Value();
    name_ = name.Value();
    icon_->SetVisibility(Visibility::HitTestInvisible);
    name_->SetVisibility(Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> BrowserFolderRow::Bind(TableItem item) noexcept {
    const BrowserItem* folder = view_.Model().Find(static_cast<uint32>(item.key));
    TreeView* tree = view_.FolderTree();
    if (!initialized_ || !folder || !tree) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    const bool expanded = item.hasChildren && item.expanded;
    expander_->Bind(item);
    auto styled =
        icon_->SetStyleBrush(StyleBrush::Svg(expanded ? FolderOpenIcon : browser_types::Folder.icon,
                                             FolderIconSize, browser_types::Folder.tint));

    if (styled) {
        styled = context_->text.SetText(*name_, folder->name.View(), NormalFont);
    }

    if (!styled) {
        Log::Warning(LogBrowserFolderRow, "Folder row {Key} could not be bound: {Error}", item.key,
                     ErrorCodeName(styled.Error()));
    }

    InvalidateLayout();
    return styled;
}

void BrowserFolderRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

uint64 BrowserFolderRow::Key() const noexcept {
    return item_.key;
}

ExpanderArrow* BrowserFolderRow::Expander() const noexcept {
    return expander_.Get();
}

Vec2 BrowserFolderRow::ComputeDesiredSize(float) const noexcept {
    return {0, BrowserFolderRowHeight};
}

Result<void> BrowserFolderRow::Arrange(const Geometry& geometry) noexcept {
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

Result<void> BrowserFolderRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    const bool dropTarget = view_.IsOsFileDropTarget(item_.key, true);
    if (!selected_ && !dropTarget) {
        return Result<void>::Success();
    }

    const StyleBrush brush =
        dropTarget ? StyleBrush::RoundedBox(ThemeSlot::Select, 0, ThemeSlot::Foreground, 1.5f)
                   : StyleBrush::Color(ThemeSlot::Select);
    return list.TryAddBrush(GetGeometry(), brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

DragOverReply BrowserFolderRow::OnDragOver(const DragEvent& event) noexcept {
    // 받은 폴더 id를 기억해 Leave에서 지운다(행이 다른 항목으로 다시 묶여도 그 강조를 지운다).
    const auto id = static_cast<uint32>(Key());
    const DragOverReply reply =
        view_.OsFileDragOverFolder(event, id, true, GetGeometry().Contains(event.pointer.position));
    dropFolder_ = reply == DragOverReply::Accept ? id : BrowserNoItem;
    return reply;
}

void BrowserFolderRow::OnDragLeave(const DragEvent&) noexcept {
    if (dropFolder_ != BrowserNoItem) {
        view_.OsFileDragLeaveFolder(dropFolder_, true);
        dropFolder_ = BrowserNoItem;
    }
}

bool BrowserFolderRow::OnDrop(const DragEvent& event) noexcept {
    dropFolder_ = BrowserNoItem;
    return view_.OsFileDropOnFolder(event, static_cast<uint32>(Key()), true,
                                    GetGeometry().Contains(event.pointer.position));
}

} // namespace rocks::ui::gallery
