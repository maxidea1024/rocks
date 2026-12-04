#include "BrowserAssetRow.h"

#include "BrowserView.h"

#include <UiCore/DragEvent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <UiCore/PaintList.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogBrowserAssetRow{"UiDemo.ContentBrowser"};
// 타일·목록 칸 수치다(UE SAssetView 기본 타일 — 썸네일 64).
constexpr Vec2 TileIconSize{64, 64};
constexpr Vec2 ListIconSize{16, 16};
constexpr float AssetCellGap = 4.0f;
constexpr float TileOuterMargin = 4.0f;
constexpr float TileInnerPadding = 7.0f;
constexpr float TileCaptionGap = 3.0f;
constexpr float TileNameHeight = 19.0f;
constexpr float TileCornerRadius = 3.0f;
constexpr float TileBorderWidth = 1.0f;
constexpr float TileStatusDiameter = 8.0f;
constexpr float TileStatusInset = 4.0f;
constexpr StringView DirtyMark = "*";

struct AssetTileGeometry {
    Geometry card;
    Geometry thumbnail;
};

AssetTileGeometry GetAssetTileGeometry(const Geometry& slot) noexcept {
    const Vec2 cardSize{math::Max(0.0f, slot.size.x - 2 * TileOuterMargin),
                        math::Max(0.0f, slot.size.y - 2 * TileOuterMargin)};
    const Geometry card =
        slot.MakeChild(cardSize, {1, 0, 0, 1, TileOuterMargin, TileOuterMargin}, {}, {});
    const float side = math::Max(0.0f, cardSize.x - 2 * TileInnerPadding);
    return {card,
            card.MakeChild({side, side}, {1, 0, 0, 1, TileInnerPadding, TileInnerPadding}, {}, {})};
}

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
    const bool tile = mode_ == BrowserViewMode::Tiles;
    auto type = MakeText(context, {}, tile ? SmallBoldFont : NormalFont,
                         ColorRef::FromTheme(tile ? ThemeSlot::Foreground : ThemeSlot::White25));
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
    if (ready && tile) {
        TextLabel* name = label.Value()->Label();
        auto marker = shaper->ShapeEllipsis(allocator_, NormalFontSize);
        if (!marker) {
            return Result<void>::Failure(marker.Error());
        }

        name->SetEllipsisMarker(marker.Value());
        name->SetOverflow(TextOverflow::End);
        name->SetClipToBounds(true);
        ready = name->SetWrapping(0, text::TextAlignment::Center);
        if (ready) {
            ready = name->SetFullTextToolTip(true);
        }

        if (ready) {
            type.Value()->SetClipToBounds(true);
            ready = type.Value()->SetWrapping(0, text::TextAlignment::Center);
        }
    }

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
        bound =
            context_->text.SetText(*type_, entry->type->name,
                                   mode_ == BrowserViewMode::Tiles ? SmallBoldFont : NormalFont);
    }

    StringBuilder<> path(allocator_);
    if (bound && mode_ == BrowserViewMode::List) {
        bound = view_.Model().AppendFolderPath(entry->id, path);
        if (bound) {
            bound = context_->text.SetText(*path_, path.View(), NormalFont);
        }
    }

    hasUnsavedChanges_ = entry->dirty;
    dirty_->SetVisibility(hasUnsavedChanges_ && mode_ == BrowserViewMode::List
                              ? Visibility::HitTestInvisible
                              : Visibility::Collapsed);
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

bool BrowserAssetRow::ContainsDropPoint(Vec2 window) const noexcept {
    return mode_ == BrowserViewMode::Tiles
               ? GetAssetTileGeometry(GetGeometry()).card.Contains(window)
               : GetGeometry().Contains(window);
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
    const auto tile = GetAssetTileGeometry(geometry);
    const float side = tile.thumbnail.size.x;
    const float iconSide = math::Min(side, TileIconSize.x);
    const float inset = (side - iconSide) * 0.5f;
    auto arranged = PlaceAssetCell(*icon_, tile.thumbnail, {inset, inset}, {iconSide, iconSide});
    const float nameTop = TileInnerPadding + side + TileCaptionGap;
    if (arranged) {
        arranged =
            PlaceAssetCell(*label_, tile.card, {TileInnerPadding, nameTop}, {side, TileNameHeight});
    }

    if (arranged) {
        arranged = PlaceAssetCell(*type_, tile.card, {TileInnerPadding, nameTop + TileNameHeight},
                                  {side, type_->GetDesiredSize().y});
    }

    return arranged;
}

Result<float> BrowserAssetRow::MeasureListColumn(BrowserView& view, GalleryContext& context,
                                                 usize column) noexcept {
    if (column > BrowserPathColumn) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    TextLabel label(context.allocator);
    float dirtyWidth = 0;
    if (column == BrowserNameColumn) {
        if (auto shaped = context.text.SetText(label, DirtyMark, NormalFont); !shaped) {
            return Result<float>::Failure(shaped.Error());
        }

        dirtyWidth = label.ComputeDesiredSize(1).x + AssetCellGap;
    }

    const BrowserModel& model = view.Model();
    StringBuilder<> path(context.allocator);
    float widest = 0;
    for (uint32 id : view.Shown()) {
        const BrowserItem* item = model.Find(id);
        if (!item) {
            return Result<float>::Failure(ErrorCode::NotFound);
        }

        StringView text;
        float padding = 2 * AssetCellGap;
        if (column == BrowserNameColumn) {
            text = item->name.View();
            padding += ListIconSize.x + AssetCellGap;
            if (item->dirty) {
                padding += dirtyWidth;
            }
        } else if (column == BrowserTypeColumn) {
            text = item->type->name;
        } else {
            path.Clear();
            if (auto built = model.AppendFolderPath(id, path); !built) {
                return Result<float>::Failure(built.Error());
            }

            text = path.View();
        }

        if (auto shaped = context.text.SetText(label, text, NormalFont); !shaped) {
            return Result<float>::Failure(shaped.Error());
        }

        widest = math::Max(widest, padding + label.ComputeDesiredSize(1).x);
    }

    return Result<float>::Success(widest);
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
    if (mode_ == BrowserViewMode::Tiles) {
        const auto tile = GetAssetTileGeometry(GetGeometry());
        const auto paint = [&](const Geometry& area, const StyleBrush& brush) noexcept {
            return list.TryAddBrush(area, brush.Resolve(list.Theme(), list.ColorContext()),
                                    LinearColor{1, 1, 1, 1}, layer);
        };
        const bool dropTarget = view_.IsOsFileDropTarget(item_.key, false);
        const ThemeSlot cardColor = dropTarget  ? ThemeSlot::Select
                                    : selected_ ? ThemeSlot::SelectInactive
                                                : ThemeSlot::Dropdown;
        auto painted =
            paint(tile.card,
                  StyleBrush::RoundedBox(cardColor, TileCornerRadius,
                                         dropTarget ? ThemeSlot::Foreground : ThemeSlot::Recessed,
                                         dropTarget ? 2.0f : TileBorderWidth));
        if (painted) {
            painted =
                paint(tile.thumbnail, StyleBrush::RoundedBox(ThemeSlot::Header, TileCornerRadius,
                                                             ThemeSlot::Recessed, TileBorderWidth));
        }

        if (painted && tile.thumbnail.size.x >= TileStatusDiameter + 2 * TileStatusInset) {
            const Geometry dot =
                tile.thumbnail.MakeChild({TileStatusDiameter, TileStatusDiameter},
                                         {1, 0, 0, 1, TileStatusInset, TileStatusInset}, {}, {});
            painted =
                paint(dot, StyleBrush::RoundedBox(
                               hasUnsavedChanges_ ? ThemeSlot::Warning : ThemeSlot::Success,
                               TileStatusDiameter * 0.5f, ThemeSlot::Recessed, TileBorderWidth));
        }

        return painted;
    }

    const bool dropTarget = view_.IsOsFileDropTarget(item_.key, false);
    if (!selected_ && !dropTarget && item_.listIndex % 2 == 0) {
        return Result<void>::Success();
    }

    StyleBrush background =
        dropTarget ? StyleBrush::RoundedBox(ThemeSlot::Select, 0, ThemeSlot::Foreground, 1.5f)
                   : StyleBrush::Color(selected_ ? ThemeSlot::Select : ThemeSlot::Header);
    background.opacity = selected_ || dropTarget ? 1.0f : GalleryAlternateRowOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

DragOverReply BrowserAssetRow::OnDragOver(const DragEvent& event) noexcept {
    // 받은 폴더 id를 기억해 Leave에서 지운다(행이 다른 항목으로 다시 묶여도 그 강조를 지운다).
    const auto id = static_cast<uint32>(Key());
    const DragOverReply reply =
        view_.OsFileDragOverFolder(event, id, false, ContainsDropPoint(event.pointer.position));
    dropFolder_ = reply == DragOverReply::Accept ? id : BrowserNoItem;
    return reply;
}

void BrowserAssetRow::OnDragLeave(const DragEvent&) noexcept {
    if (dropFolder_ != BrowserNoItem) {
        view_.OsFileDragLeaveFolder(dropFolder_, false);
        dropFolder_ = BrowserNoItem;
    }
}

bool BrowserAssetRow::OnDrop(const DragEvent& event) noexcept {
    dropFolder_ = BrowserNoItem;
    return view_.OsFileDropOnFolder(event, static_cast<uint32>(Key()), false,
                                    ContainsDropPoint(event.pointer.position));
}

} // namespace rocks::ui::gallery
