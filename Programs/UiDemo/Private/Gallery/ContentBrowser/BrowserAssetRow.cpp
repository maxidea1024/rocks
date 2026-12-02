#include "BrowserAssetRow.h"

#include "BrowserView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/PaintList.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogBrowserAssetRow{"UiDemo.ContentBrowser"};
// 타일·목록 칸 수치다(UE SAssetView 기본 타일 — 썸네일 64).
constexpr Vec2 TileIconSize{64, 64};
constexpr Vec2 ListIconSize{16, 16};
constexpr float AssetCellGap = 4.0f;
constexpr float TilePadding = 6.0f;
constexpr StringView DirtyMark = "*";

Result<void> PlaceAssetCell(Element& child, const Geometry& row, Vec2 at, Vec2 size) noexcept {
    if (child.GetVisibility() == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(row.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
}

} // namespace

BrowserAssetRow::BrowserAssetRow(Allocator& allocator, BrowserView& view,
                                 BrowserViewMode mode) noexcept
    : Element(allocator), allocator_(allocator), view_(view), mode_(mode) {
}

BrowserAssetRow::~BrowserAssetRow() noexcept = default;

Result<void> BrowserAssetRow::Initialize(GalleryContext& context,
                                         const SharedPtr<TextShaper>& shaper) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<InlineEditableText>::TryMake(allocator_, allocator_, shaper, Platform{});
    auto dirty = MakeText(context, DirtyMark);
    auto type = MakeText(context, {}, SmallFont, ColorRef::FromTheme(ThemeSlot::White25));
    auto path = MakeText(context, {}, NormalFont, ColorRef::FromTheme(ThemeSlot::White25));
    if (!icon || !label || !dirty || !type || !path) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(mode_ == BrowserViewMode::Tiles ? TileIconSize : ListIconSize);
    BrowserAssetRow* self = this;
    auto ready = label.Value()->Initialize(
        {.text = {},
         .fontSize = NormalFontSize,
         .isSelected =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->IsRowSelected(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->view_.ValidateName(self->Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
             [self](StringView text, TextCommitReason reason) noexcept {
                 self->view_.CommitRename(self->Key(), text, reason);
             })});
    SharedPtr<Element> parts[] = {icon.Value(), label.Value(), dirty.Value(), type.Value(),
                                  path.Value()};
    for (const SharedPtr<Element>& part : parts) {
        if (ready) {
            ready = TryAddChild(part);
        }
    }

    if (!ready) {
        return ready;
    }

    context_ = &context;
    icon_ = icon.Value();
    label_ = label.Value();
    dirty_ = dirty.Value();
    type_ = type.Value();
    path_ = path.Value();
    icon_->SetVisibility(Visibility::HitTestInvisible);
    dirty_->SetVisibility(Visibility::HitTestInvisible);
    type_->SetVisibility(Visibility::HitTestInvisible);
    path_->SetVisibility(mode_ == BrowserViewMode::List ? Visibility::HitTestInvisible
                                                        : Visibility::Collapsed);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> BrowserAssetRow::Bind(TableItem item) noexcept {
    const BrowserItem* entry = view_.Model().Find(static_cast<uint32>(item.key));
    if (!initialized_ || !entry) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 항목에 다시 묶이면 앞 항목의 편집·다시 누르기 예약을 버린다(26.8절).
    if (item_.key != item.key) {
        label_->CancelPendingEnter();
        label_->CancelEditMode();
    }

    item_ = item;
    label_->SetReadOnly(view_.Model().IsFixed(entry->id));
    const Vec2 iconSize = mode_ == BrowserViewMode::Tiles ? TileIconSize : ListIconSize;
    auto bound =
        icon_->SetStyleBrush(StyleBrush::Svg(entry->type->icon, iconSize, entry->type->tint));
    if (bound && !label_->IsInEditMode()) {
        bound = label_->SetText(entry->name.View());
    }

    if (bound) {
        bound = context_->text.SetText(*type_, entry->type->name,
                                       mode_ == BrowserViewMode::Tiles ? SmallFont : NormalFont);
    }

    StringBuilder<> path(allocator_);
    if (bound && mode_ == BrowserViewMode::List) {
        bound = view_.Model().AppendFolderPath(entry->id, path);
        if (bound) {
            bound = context_->text.SetText(*path_, path.View(), NormalFont);
        }
    }

    dirty_->SetVisibility(entry->dirty ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (!bound) {
        Log::Warning(LogBrowserAssetRow, "Asset row {Key} could not be bound: {Error}", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void BrowserAssetRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

bool BrowserAssetRow::IsRowSelected() const noexcept {
    const ListView* view = view_.AssetView();
    return selected_ && view && view->SelectedKeys().Size() == 1;
}

uint64 BrowserAssetRow::Key() const noexcept {
    return item_.key;
}

InlineEditableText* BrowserAssetRow::Label() const noexcept {
    return label_.Get();
}

Vec2 BrowserAssetRow::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> BrowserAssetRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    return mode_ == BrowserViewMode::Tiles ? ArrangeTile(geometry) : ArrangeListRow(geometry);
}

Result<void> BrowserAssetRow::ArrangeTile(const Geometry& geometry) noexcept {
    // [큰 아이콘(가운데) / 이름 + * / 형식] — UE SAssetTileItem.
    const float inner = geometry.size.x - 2 * TilePadding;
    auto arranged = PlaceAssetCell(
        *icon_, geometry, {(geometry.size.x - TileIconSize.x) * 0.5f, TilePadding}, TileIconSize);
    float y = TilePadding + TileIconSize.y + AssetCellGap;
    const float lineHeight = label_->GetDesiredSize().y;
    const float dirtyWidth = dirty_->GetVisibility() == Visibility::Collapsed
                                 ? 0.0f
                                 : dirty_->GetDesiredSize().x + AssetCellGap;
    const float labelWidth = inner > dirtyWidth ? inner - dirtyWidth : 0.0f;
    if (arranged) {
        arranged = PlaceAssetCell(*label_, geometry, {TilePadding, y}, {labelWidth, lineHeight});
    }

    if (arranged) {
        arranged = PlaceAssetCell(*dirty_, geometry, {TilePadding + labelWidth + AssetCellGap, y},
                                  dirty_->GetDesiredSize());
    }

    y += lineHeight;
    if (arranged) {
        arranged = PlaceAssetCell(*type_, geometry, {TilePadding, y},
                                  {inner > 0 ? inner : 0.0f, type_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> BrowserAssetRow::ArrangeListRow(const Geometry& geometry) noexcept {
    HeaderRow* header = view_.Header();
    if (!header) {
        return Result<void>::Success();
    }

    // [아이콘 + 이름 + * | 형식 | 경로] — 열 머리 열 배치를 따른다(UE SAssetColumnItem).
    const HeaderColumnLayout name = header->ColumnLayout(BrowserNameColumn);
    const HeaderColumnLayout type = header->ColumnLayout(BrowserTypeColumn);
    const HeaderColumnLayout path = header->ColumnLayout(BrowserPathColumn);
    const auto middle = [&](float height) noexcept { return (geometry.size.y - height) * 0.5f; };
    float x = name.x + AssetCellGap;
    auto arranged = PlaceAssetCell(*icon_, geometry, {x, middle(ListIconSize.y)}, ListIconSize);
    x += ListIconSize.x + AssetCellGap;
    const float dirtyWidth = dirty_->GetVisibility() == Visibility::Collapsed
                                 ? 0.0f
                                 : dirty_->GetDesiredSize().x + AssetCellGap;
    const float nameRight = name.x + name.width - AssetCellGap - dirtyWidth;
    const float labelWidth = nameRight > x ? nameRight - x : 0.0f;
    if (arranged) {
        arranged = PlaceAssetCell(*label_, geometry, {x, 0}, {labelWidth, geometry.size.y});
    }

    if (arranged) {
        arranged = PlaceAssetCell(
            *dirty_, geometry, {x + labelWidth + AssetCellGap, middle(dirty_->GetDesiredSize().y)},
            dirty_->GetDesiredSize());
    }

    type_->SetVisibility(type.visible ? Visibility::HitTestInvisible : Visibility::Collapsed);
    path_->SetVisibility(path.visible ? Visibility::HitTestInvisible : Visibility::Collapsed);
    if (arranged && type.visible) {
        arranged = PlaceAssetCell(*type_, geometry,
                                  {type.x + AssetCellGap, middle(type_->GetDesiredSize().y)},
                                  {type.width - 2 * AssetCellGap, type_->GetDesiredSize().y});
    }

    if (arranged && path.visible) {
        arranged = PlaceAssetCell(*path_, geometry,
                                  {path.x + AssetCellGap, middle(path_->GetDesiredSize().y)},
                                  {path.width - 2 * AssetCellGap, path_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> BrowserAssetRow::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!selected_) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(
        GetGeometry(),
        StyleBrush::Color(ThemeSlot::Select).Resolve(list.Theme(), list.ColorContext()),
        LinearColor{1, 1, 1, 1}, layer);
}

} // namespace rocks::ui::gallery
