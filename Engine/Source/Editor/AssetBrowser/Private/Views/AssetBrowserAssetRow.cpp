#include "AssetBrowserAssetRow.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserClipboard.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserRowHost.h"
#include "AssetBrowserViewMetrics.h"
#include "AssetBrowserView.h"
#include "AssetPreviewOverlay.h"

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
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 타일·목록 칸 수치다(견본과 같다 — 타일 크기는 AssetTileMetrics).
constexpr Vec2 ListIconSize{16, 16};
constexpr float AssetCellGap = 4.0f;
// 이름 자리가 없는 타일에서 이름을 고치는 상자의 높이다.
constexpr float TileEditHeight = 19.0f;
constexpr float TileCornerRadius = 3.0f;
constexpr float TileBorderWidth = 1.0f;
// 목록 줄무늬 불투명도다(테마 Header 색에 곱한다 — 견본과 같은 값, 22.5절 ST8a4 1).
constexpr float AlternateRowOpacity = 0.65f;
// 열 머리 없는 목록에서 형식 글자가 차지하는 폭 비율이다(에셋 선택기).
constexpr float BareTypeFraction = 0.35f;
constexpr ui::FontStyle NormalFont{ui::Typeface::Regular, ui::NormalFontSize};
// 이름 자리가 없는 타일에서 형식을 풀지 못한 에셋의 툴팁이다.
constexpr TextLiteral NameAndReasonText =
    Loc("AssetBrowser.Tile.UnknownTypeToolTip", "{Name}\n{Reason}");
constexpr ui::FontStyle TileTypeFont{ui::Typeface::Bold, ui::SmallFontSize};

struct AssetTileGeometry {
    ui::Geometry card;
    ui::Geometry thumbnail;
};

AssetTileGeometry GetAssetTileGeometry(const ui::Geometry& slot) noexcept {
    const Vec2 cardSize{math::Max(0.0f, slot.size.x - 2 * AssetTileOuterMargin),
                        math::Max(0.0f, slot.size.y - 2 * AssetTileOuterMargin)};
    const ui::Geometry card =
        slot.MakeChild(cardSize, {1, 0, 0, 1, AssetTileOuterMargin, AssetTileOuterMargin}, {}, {});
    const float side = math::Max(0.0f, cardSize.x - 2 * AssetTileInnerPadding);
    return {card,
            card.MakeChild({side, side}, {1, 0, 0, 1, AssetTileInnerPadding, AssetTileInnerPadding},
                           {}, {})};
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
         .multiLine = tile,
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
         .onExitEditingMode = Delegate<void()>::CreateLambda([self]() noexcept {
             self->label_->SetReadOnly(true);
             if (!self->HasVisibleCaption()) {
                 self->label_->SetVisibility(ui::Visibility::Collapsed);
             }
         })});
    // 칸보다 긴 이름은 끝을 줄인다(목록에서는 옆의 형식 칸을 덮지 않는다). 타일은 이름 자리가 찰
    // 때까지 단어 경계에서 줄을 바꾼 다음 줄인다.
    ui::TextLabel* name = label.Value()->Label();
    if (ready) {
        ready = ui::EnableEllipsis(*name, allocator_, shaper, ui::NormalFontSize,
                                   tile ? ui::TextOverflow::MultiLineEnd : ui::TextOverflow::End);
    }

    if (ready && tile) {
        ready = name->EnableIdentifierBreaks();
    }

    if (ready) {
        ready = ui::EnableEllipsis(*type.Value(), allocator_, shaper,
                                   tile ? TileTypeFont.size : NormalFont.size);
    }

    if (ready && !tile) {
        ready = ui::EnableEllipsis(*path.Value(), allocator_, shaper, ui::NormalFontSize,
                                   ui::TextOverflow::Middle);
    }

    // 형식·경로 글자색이다(타일 형식은 전경색, 목록은 흐린 전경색이다).
    type.Value()->SetColor(tile ? ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground)
                                : ui::ColorRef{ui::ColorSource::SubduedForeground});
    path.Value()->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    if (ready) {
        ready = MakePicture();
    }

    // 재생 버튼은 썸네일 위, 글자 아래다 — 이름 자리가 없는 크기에서는 고치는 이름이 썸네일에
    // 겹치므로 이름 칸이 마우스를 먼저 받는다.
    if (ready && tile) {
        auto preview = SharedPtr<AssetPreviewOverlay>::TryMake(allocator_, allocator_, view_);
        if (!preview) {
            return Result<void>::Failure(preview.Error());
        }

        ready = preview.Value()->Initialize();
        if (ready) {
            ready = TryAddChild(preview.Value());
        }

        preview_ = Move(preview.Value());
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
    showsFolder_ = values.folder;
    hint_.Reset(*this);
    if (preview_) {
        preview_->Bind(item.key);
    }

    const bool tile = mode_ == AssetBrowserViewMode::Tiles;
    const SharedPtr<ui::TextShaper>& shaper = view_.Shaper();
    auto bound = ShowPicture(values.asset, values.icon, values.tint, values.folder);
    if (bound) {
        bound = label_->SetText(values.name);
    }

    if (bound) {
        bound = SyncCaption(values.name, values.type);
    }

    // 폴더 이름은 가운데, 에셋 이름은 왼쪽이다(UE SAssetTileItem).
    if (bound && tile) {
        bound = label_->Label()->SetLayoutOptions(
            0, values.folder ? text::TextAlignment::Center : text::TextAlignment::Left, true);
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

Result<void> AssetBrowserAssetRow::ShowPicture(AssetId asset, ui::VectorImageKey icon,
                                               ui::ThemeSlot tint, bool isFolder) noexcept {
    if (mode_ != AssetBrowserViewMode::Tiles) {
        return icon_->SetStyleBrush(ui::StyleBrush::Svg(icon, ListIconSize, tint));
    }

    const float side = AssetTileMetricsOf(view_.ThumbnailSize()).icon;
    return thumbnail_->Show({.asset = asset,
                             .icon = ui::StyleBrush::Svg(icon, {side, side}, tint),
                             .tint = tint,
                             .hasStrip = !isFolder});
}

Result<void> AssetBrowserAssetRow::SyncCaption(StringView name,
                                               const AssetBrowserType* type) noexcept {
    const Text reason = type != nullptr ? type->unknownReason.Clone() : Text();
    if (mode_ != AssetBrowserViewMode::Tiles) {
        return ui::SetTextToolTip(*this, allocator_, view_.Shaper(), reason);
    }

    const bool hasCaption = AssetTileMetricsOf(view_.ThumbnailSize()).hasCaption;
    label_->SetVisibility(hasCaption || label_->IsInEditMode() ? ui::Visibility::Visible
                                                               : ui::Visibility::Collapsed);
    // 폴더 그림에는 형식 글이 없다(UE GetAssetClassLabelVisibility).
    type_->SetVisibility(hasCaption && type != nullptr ? ui::Visibility::HitTestInvisible
                                                       : ui::Visibility::Collapsed);
    if (hasCaption) {
        return ui::SetTextToolTip(*this, allocator_, view_.Shaper(), reason);
    }

    // 이름이 없는 크기에서는 타일의 툴팁이 이름이다.
    const Text shownName = Text::FromValue(name);
    if (reason.IsEmpty()) {
        return ui::SetTextToolTip(*this, allocator_, view_.Shaper(), shownName);
    }

    return ui::SetTextToolTip(
        *this, allocator_, view_.Shaper(),
        Text::Format(NameAndReasonText, {{"Name", shownName.Clone()}, {"Reason", reason.Clone()}}));
}

void AssetBrowserAssetRow::ApplyThumbnailSize() noexcept {
    RowValues values;
    if (mode_ != AssetBrowserViewMode::Tiles || !initialized_ ||
        !FindRowValues(view_, item_.key, values)) {
        return;
    }

    auto applied = ShowPicture(values.asset, values.icon, values.tint, values.folder);
    if (applied) {
        applied = SyncCaption(values.name, values.type);
    }

    if (!applied) {
        Log::Warning(LogAssetBrowser, "Asset Browser row {Key} could not be resized ({Error})",
                     item_.key, ErrorCodeName(applied.Error()));
    }

    InvalidateLayout();
}

bool AssetBrowserAssetRow::HasVisibleCaption() const noexcept {
    return mode_ != AssetBrowserViewMode::Tiles ||
           AssetTileMetricsOf(view_.ThumbnailSize()).hasCaption;
}

void AssetBrowserAssetRow::ReleaseThumbnail() noexcept {
    if (thumbnail_) {
        thumbnail_->Clear();
    }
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
    // 가장 작은 타일도 이름을 고치는 동안은 이름이 보인다.
    label_->SetVisibility(ui::Visibility::Visible);
    label_->EnterEditingMode(user);
}

ui::InlineEditableText* AssetBrowserAssetRow::NameEditor() const noexcept {
    return label_.Get();
}

ui::TextLabel* AssetBrowserAssetRow::TypeLabel() const noexcept {
    return type_.Get();
}

bool AssetBrowserAssetRow::ShowsFolder() const noexcept {
    return showsFolder_;
}

AssetPreviewOverlay* AssetBrowserAssetRow::PreviewOverlay() const noexcept {
    return preview_.Get();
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
    if (arranged && preview_) {
        arranged = PlaceAssetCell(*preview_, tile.thumbnail, {}, tile.thumbnail.size);
    }

    // 이름 자리가 없는 크기에서 고치는 이름은 썸네일 아래쪽에 겹친다.
    const bool hasCaption = HasVisibleCaption();
    const float nameHeight = hasCaption ? AssetTileNameHeight : TileEditHeight;
    const float nameTop =
        AssetTileInnerPadding + side + (hasCaption ? AssetTileCaptionGap : -nameHeight);
    if (arranged) {
        arranged = PlaceAssetCell(*label_, tile.card, {AssetTileInnerPadding, nameTop},
                                  {side, nameHeight});
    }

    if (arranged) {
        const float typeHeight = type_->GetDesiredSize().y;
        const float typeTop = nameTop + nameHeight + AssetTileTypeHeight - typeHeight;
        arranged =
            PlaceAssetCell(*type_, tile.card, {AssetTileInnerPadding, typeTop}, {side, typeHeight});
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
