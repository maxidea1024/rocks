#include "AssetBrowserAssetRow.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserClipboard.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserRowHost.h"
#include "AssetBrowserView.h"

#include <EditorFramework/Thumbnails/AssetThumbnail.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/DragEvent.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 타일·목록 칸 수치다(견본과 같다 — UE SAssetView 기본 타일, 썸네일 64).
constexpr Vec2 TileIconSize{64, 64};
constexpr Vec2 ListIconSize{16, 16};
constexpr float AssetCellGap = 4.0f;
constexpr float TileOuterMargin = 4.0f;
constexpr float TileInnerPadding = 7.0f;
constexpr float TileCaptionGap = 3.0f;
constexpr float TileNameHeight = 19.0f;
constexpr float TileCornerRadius = 3.0f;
constexpr float TileBorderWidth = 1.0f;
// 목록 줄무늬 불투명도다(테마 Header 색에 곱한다 — 견본과 같은 값, 22.5절 ST8a4 1).
constexpr float AlternateRowOpacity = 0.65f;
// 열 머리 없는 목록에서 형식 글자가 차지하는 폭 비율이다(에셋 선택기).
constexpr float BareTypeFraction = 0.35f;
constexpr ui::FontStyle NormalFont{ui::Typeface::Regular, ui::NormalFontSize};
constexpr ui::FontStyle TileTypeFont{ui::Typeface::Bold, ui::SmallFontSize};

struct AssetTileGeometry {
    ui::Geometry card;
    ui::Geometry thumbnail;
};

AssetTileGeometry GetAssetTileGeometry(const ui::Geometry& slot) noexcept {
    const Vec2 cardSize{math::Max(0.0f, slot.size.x - 2 * TileOuterMargin),
                        math::Max(0.0f, slot.size.y - 2 * TileOuterMargin)};
    const ui::Geometry card =
        slot.MakeChild(cardSize, {1, 0, 0, 1, TileOuterMargin, TileOuterMargin}, {}, {});
    const float side = math::Max(0.0f, cardSize.x - 2 * TileInnerPadding);
    return {card,
            card.MakeChild({side, side}, {1, 0, 0, 1, TileInnerPadding, TileInnerPadding}, {}, {})};
}

Result<void> PlaceAssetCell(ui::Element& child, const ui::Geometry& row, Vec2 at,
                            Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(row.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
}

// 항목 하나의 표시 값이다(폴더 카드 또는 에셋).
struct RowValues {
    // 에셋 id다(폴더 카드는 비었다).
    AssetId asset;
    StringView name;
    // 에셋 행의 형식 칸이다(폴더 카드는 null).
    const AssetBrowserType* type = nullptr;
    StringView path;
    ui::VectorImageKey icon;
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    bool folder = false;
};

bool FindRowValues(const AssetBrowserRowHost& view, uint64 key, RowValues& out) noexcept {
    const AssetBrowserModel& model = view.Model();
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    if (!entry.IsValid()) {
        return false;
    }

    if (entry.folder) {
        const AssetBrowserFolder& folder = *model.Folder(entry.index);
        out = {.asset = {},
               .name = view.FolderLabel(entry.index),
               .type = nullptr,
               .path = folder.path.View(),
               .icon = AssetFolderIcon,
               .tint = AssetFolderTint,
               .folder = true};
        return true;
    }

    const AssetBrowserItem& item = model.ItemAt(entry.index);
    const AssetBrowserType& type = model.Type(item.type);
    out = {.asset = item.id,
           .name = item.Name(),
           .type = &type,
           .path = model.Folder(item.folder)->path.View(),
           .icon = type.icon,
           .tint = type.tint,
           .folder = false};
    return true;
}

// 폴더 카드의 형식 문구다(UE 폴더 타일 "Folder").

} // namespace

AssetBrowserAssetRow::AssetBrowserAssetRow(Allocator& allocator, AssetBrowserRowHost& view,
                                           AssetBrowserViewMode mode) noexcept
    : Element(allocator), allocator_(allocator), view_(view), mode_(mode) {
}

AssetBrowserAssetRow::~AssetBrowserAssetRow() noexcept = default;

Result<void> AssetBrowserAssetRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const SharedPtr<ui::TextShaper>& shaper = view_.Shaper();
    auto label = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, shaper,
                                                            AssetBrowserClipboard());
    auto type = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto path = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!label || !type || !path) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const bool tile = mode_ == AssetBrowserViewMode::Tiles;
    AssetBrowserAssetRow* self = this;
    // 이름은 F2·문맥 메뉴가 BeginEditing으로 그 행만 편집 상태로 둔다(그 밖은 읽기 전용 — 22.5절
    // ST8a5b 2). 끝나면 다시 읽기 전용이다.
    auto ready = label.Value()->Initialize(
        {.text = {},
         .fontSize = ui::NormalFontSize,
         .readOnly = true,
         .isSelected =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->IsRowSelected(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [self](StringView text, Text& error) noexcept {
                 return self->view_.ValidateName(self->Key(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [self](StringView text, ui::TextCommitReason reason) noexcept {
                 self->view_.CommitRename(self->Key(), text, reason);
             }),
         .onExitEditingMode = Delegate<void()>::CreateLambda(
             [self]() noexcept { self->label_->SetReadOnly(true); })});
    if (ready && tile) {
        ui::TextLabel* name = label.Value()->Label();
        auto marker = ui::MakeEllipsisMarker(allocator_, shaper, ui::NormalFontSize);
        if (!marker) {
            return Result<void>::Failure(marker.Error());
        }

        name->SetEllipsisMarker(marker.Value());
        name->SetOverflow(ui::TextOverflow::End);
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

    // 형식·경로 글자색이다(타일 형식은 전경색, 목록은 흰색 25% — 견본과 같다).
    type.Value()->SetColor(
        ui::ColorRef::FromTheme(tile ? ui::ThemeSlot::Foreground : ui::ThemeSlot::White25));
    path.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    if (ready) {
        ready = MakePicture();
    }

    SharedPtr<ui::Element> parts[] = {label.Value(), type.Value(), path.Value()};
    for (const SharedPtr<ui::Element>& part : parts) {
        if (ready) {
            ready = TryAddChild(part);
        }
    }

    if (!ready) {
        return ready;
    }

    label_ = label.Value();
    type_ = type.Value();
    path_ = path.Value();
    type_->SetVisibility(ui::Visibility::HitTestInvisible);
    path_->SetVisibility(mode_ == AssetBrowserViewMode::List ? ui::Visibility::HitTestInvisible
                                                             : ui::Visibility::Collapsed);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> AssetBrowserAssetRow::MakePicture() noexcept {
    if (mode_ == AssetBrowserViewMode::Tiles) {
        auto thumbnail =
            SharedPtr<AssetThumbnail>::TryMake(allocator_, allocator_, view_.Thumbnails());
        if (!thumbnail) {
            return Result<void>::Failure(thumbnail.Error());
        }

        thumbnail_ = Move(thumbnail.Value());
        return TryAddChild(thumbnail_);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<void>::Failure(icon.Error());
    }

    icon_ = Move(icon.Value());
    icon_->SetDesiredSize(ListIconSize);
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    return TryAddChild(icon_);
}

Result<void> AssetBrowserAssetRow::Bind(ui::TableItem item) noexcept {
    RowValues values;
    if (!initialized_ || !FindRowValues(view_, item.key, values)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    hint_.Reset(*this);
    const bool tile = mode_ == AssetBrowserViewMode::Tiles;
    const Vec2 iconSize = tile ? TileIconSize : ListIconSize;
    const SharedPtr<ui::TextShaper>& shaper = view_.Shaper();
    const ui::StyleBrush icon = ui::StyleBrush::Svg(values.icon, iconSize, values.tint);
    auto bound = tile ? thumbnail_->Show({.asset = values.asset,
                                          .icon = icon,
                                          .tint = values.tint,
                                          .hasStrip = !values.folder})
                      : icon_->SetStyleBrush(icon);
    if (bound) {
        bound = label_->SetText(values.name);
    }

    if (bound) {
        const ui::FontStyle& font = tile ? TileTypeFont : NormalFont;
        bound = values.folder ? type_->BindText(AssetBrowserFolderTypeText, shaper, font)
                              : type_->BindText(view_.TypeText(*values.type), shaper, font);
    }

    if (bound && mode_ == AssetBrowserViewMode::List) {
        bound = ui::BindPlainLabel(*path_, shaper, Text::FromValue(values.path), NormalFont.size);
    }

    if (!bound) {
        Log::Warning(LogAssetBrowser, "Asset Browser row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void AssetBrowserAssetRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

bool AssetBrowserAssetRow::IsRowSelected() const noexcept {
    const ui::ListView* view = view_.AssetView();
    return selected_ && view && view->SelectedKeys().Size() == 1;
}

uint64 AssetBrowserAssetRow::Key() const noexcept {
    return item_.key;
}

void AssetBrowserAssetRow::BeginEditing(uint32 user) noexcept {
    if (!label_) {
        return;
    }

    label_->SetReadOnly(false);
    label_->EnterEditingMode(user);
}

ui::InlineEditableText* AssetBrowserAssetRow::NameEditor() const noexcept {
    return label_.Get();
}

ui::TextLabel* AssetBrowserAssetRow::TypeLabel() const noexcept {
    return type_.Get();
}

Vec2 AssetBrowserAssetRow::ComputeDesiredSize(float) const noexcept {
    return {};
}

Result<void> AssetBrowserAssetRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    return mode_ == AssetBrowserViewMode::Tiles ? ArrangeTile(geometry) : ArrangeListRow(geometry);
}

Result<void> AssetBrowserAssetRow::ArrangeTile(const ui::Geometry& geometry) noexcept {
    const auto tile = GetAssetTileGeometry(geometry);
    const float side = tile.thumbnail.size.x;
    // 테두리를 가리지 않는다.
    const float inner = math::Max(0.0f, side - 2 * TileBorderWidth);
    auto arranged = PlaceAssetCell(*thumbnail_, tile.thumbnail, {TileBorderWidth, TileBorderWidth},
                                   {inner, inner});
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

Result<float> AssetBrowserAssetRow::MeasureListColumn(AssetBrowserRowHost& view,
                                                      usize column) noexcept {
    if (column > AssetBrowserPathColumn) {
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    ui::TextLabel label(view.RowAllocator());
    const SharedPtr<ui::TextShaper>& shaper = view.Shaper();
    float widest = 0;
    for (const uint64 key : view.Shown()) {
        RowValues values;
        if (!FindRowValues(view, key, values)) {
            return Result<float>::Failure(ErrorCode::NotFound);
        }

        StringView text = values.name;
        float padding = 2 * AssetCellGap;
        if (column == AssetBrowserNameColumn) {
            padding += ListIconSize.x + AssetCellGap;
        } else if (column == AssetBrowserTypeColumn) {
            text = values.folder ? view.FolderTypeName() : view.TypeLabel(*values.type);
        } else {
            text = values.path;
        }

        if (auto shaped = shaper->ShapeStyled(label, text, NormalFont); !shaped) {
            return Result<float>::Failure(shaped.Error());
        }

        widest = math::Max(widest, padding + label.ComputeDesiredSize(1).x);
    }

    return Result<float>::Success(widest);
}

Result<void> AssetBrowserAssetRow::ArrangeListRow(const ui::Geometry& geometry) noexcept {
    ui::HeaderRow* header = view_.Header();
    if (!header) {
        return ArrangeBareRow(geometry);
    }

    // [아이콘 + 이름 | 형식 | 경로] — 열 머리 열 배치를 따른다(UE SAssetColumnItem).
    const ui::HeaderColumnLayout name = header->ColumnLayout(AssetBrowserNameColumn);
    const ui::HeaderColumnLayout type = header->ColumnLayout(AssetBrowserTypeColumn);
    const ui::HeaderColumnLayout path = header->ColumnLayout(AssetBrowserPathColumn);
    const auto middle = [&](float height) noexcept { return (geometry.size.y - height) * 0.5f; };
    float x = name.x + AssetCellGap;
    auto arranged = PlaceAssetCell(*icon_, geometry, {x, middle(ListIconSize.y)}, ListIconSize);
    x += ListIconSize.x + AssetCellGap;
    const float nameRight = name.x + name.width - AssetCellGap;
    const float labelWidth = nameRight > x ? nameRight - x : 0.0f;
    if (arranged) {
        arranged = PlaceAssetCell(*label_, geometry, {x, 0}, {labelWidth, geometry.size.y});
    }

    type_->SetVisibility(type.visible ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    path_->SetVisibility(path.visible ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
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

Result<void> AssetBrowserAssetRow::ArrangeBareRow(const ui::Geometry& geometry) noexcept {
    // 열 머리가 없는 목록(에셋 선택기 — UE SAssetListItem): [아이콘 + 이름 | 형식]이고 형식은
    // 오른쪽 몫(BareTypeFraction)이다.
    const auto middle = [&](float height) noexcept { return (geometry.size.y - height) * 0.5f; };
    const float typeWidth = math::Max(0.0f, geometry.size.x * BareTypeFraction - AssetCellGap);
    const float typeLeft = geometry.size.x - typeWidth - AssetCellGap;
    float x = AssetCellGap;
    auto arranged = PlaceAssetCell(*icon_, geometry, {x, middle(ListIconSize.y)}, ListIconSize);
    x += ListIconSize.x + AssetCellGap;
    const float labelWidth = typeLeft - AssetCellGap > x ? typeLeft - AssetCellGap - x : 0.0f;
    if (arranged) {
        arranged = PlaceAssetCell(*label_, geometry, {x, 0}, {labelWidth, geometry.size.y});
    }

    type_->SetVisibility(ui::Visibility::HitTestInvisible);
    path_->SetVisibility(ui::Visibility::Collapsed);
    if (arranged) {
        arranged = PlaceAssetCell(*type_, geometry, {typeLeft, middle(type_->GetDesiredSize().y)},
                                  {typeWidth, type_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> AssetBrowserAssetRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (mode_ == AssetBrowserViewMode::Tiles) {
        const auto tile = GetAssetTileGeometry(GetGeometry());
        const auto paint = [&](const ui::Geometry& area, const ui::StyleBrush& brush) noexcept {
            return list.TryAddBrush(area, brush.Resolve(list.Theme(), list.ColorContext()),
                                    LinearColor{1, 1, 1, 1}, layer);
        };
        const ui::ThemeSlot cardColor =
            selected_ ? ui::ThemeSlot::SelectInactive : ui::ThemeSlot::Dropdown;
        auto painted =
            paint(tile.card, ui::StyleBrush::RoundedBox(cardColor, TileCornerRadius,
                                                        ui::ThemeSlot::Recessed, TileBorderWidth));
        if (painted) {
            painted = paint(tile.thumbnail,
                            ui::StyleBrush::RoundedBox(ui::ThemeSlot::Header, TileCornerRadius,
                                                       ui::ThemeSlot::Recessed, TileBorderWidth));
        }

        return painted;
    }

    if (!selected_ && item_.listIndex % 2 == 0) {
        return Result<void>::Success();
    }

    ui::StyleBrush background =
        ui::StyleBrush::Color(selected_ ? ui::ThemeSlot::Select : ui::ThemeSlot::Header);
    background.opacity = selected_ ? 1.0f : AlternateRowOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

ui::DragOverReply AssetBrowserAssetRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, view_.DragOverFolder(item_.key, event));
}

void AssetBrowserAssetRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    view_.LeaveFolder(event);
}

bool AssetBrowserAssetRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return view_.DropOnFolder(item_.key, event);
}

Result<void> AssetBrowserAssetRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void AssetBrowserAssetRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

} // namespace rocks::editor
