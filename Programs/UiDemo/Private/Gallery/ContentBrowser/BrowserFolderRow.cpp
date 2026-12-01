#include "BrowserFolderRow.h"

#include "BrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogBrowserFolderRow{"UiDemo.ContentBrowser"};
constexpr float FolderRowHeight = 22.0f;
constexpr float FolderIndentPerDepth = 12.0f;
constexpr float FolderRowGap = 4.0f;
constexpr Vec2 FolderExpanderSize{14, 14};
constexpr Vec2 FolderIconSize{16, 16};
constexpr VectorImageKey FolderExpandedIcon = VectorImageKey::FromPath("Common/CaretDown");
constexpr VectorImageKey FolderCollapsedIcon = VectorImageKey::FromPath("Common/CaretRight");
constexpr VectorImageKey FolderOpenIcon = VectorImageKey::FromPath("Common/FolderOpen");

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

    auto expanderIcon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto expander = SharedPtr<Button>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto name = MakeText(context, {});
    if (!expanderIcon || !expander || !icon || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    expanderIcon.Value()->SetDesiredSize(FolderExpanderSize);
    icon.Value()->SetDesiredSize(FolderIconSize);
    ButtonStyle style = SimpleButtonStyle();
    style.normalPadding = {};
    style.pressedPadding = {};
    auto ready = expander.Value()->Construct({.content = expanderIcon.Value(),
                                              .style = style,
                                              .horizontalAlignment = StackAlignment::Center,
                                              .verticalAlignment = StackAlignment::Center,
                                              .focusable = false});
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

    context_ = &context;
    expanderIcon_ = expanderIcon.Value();
    expander_ = expander.Value();
    icon_ = icon.Value();
    name_ = name.Value();
    icon_->SetVisibility(Visibility::HitTestInvisible);
    name_->SetVisibility(Visibility::HitTestInvisible);
    BrowserFolderRow* self = this;
    expander_->SetOnClicked(Delegate<void()>::CreateLambda(
        [self]() noexcept { self->view_.ToggleFolderExpansion(self->Key()); }));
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
    const bool branch = view_.Model().FolderCount(folder->id) > 0;
    const bool expanded = branch && tree->IsExpanded(item.key);
    expander_->SetVisibility(branch ? Visibility::Visible : Visibility::Hidden);
    auto styled = expanderIcon_->SetStyleBrush(
        StyleBrush::Svg(expanded ? FolderExpandedIcon : FolderCollapsedIcon, FolderExpanderSize,
                        ThemeSlot::Foreground));
    if (styled) {
        styled = icon_->SetStyleBrush(
            StyleBrush::Svg(expanded ? FolderOpenIcon : browser_types::Folder.icon, FolderIconSize,
                            browser_types::Folder.tint));
    }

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

Button* BrowserFolderRow::ExpanderButton() const noexcept {
    return expander_.Get();
}

Vec2 BrowserFolderRow::ComputeDesiredSize(float) const noexcept {
    return {0, FolderRowHeight};
}

Result<void> BrowserFolderRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = FolderRowGap + FolderIndentPerDepth * static_cast<float>(item_.depth);
    auto arranged = PlaceFolderCell(*expander_, geometry, x, FolderExpanderSize);
    x += FolderExpanderSize.x + FolderRowGap;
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
    if (!selected_) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(
        GetGeometry(),
        StyleBrush::Color(ThemeSlot::Select).Resolve(list.Theme(), list.ColorContext()),
        LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui::gallery
