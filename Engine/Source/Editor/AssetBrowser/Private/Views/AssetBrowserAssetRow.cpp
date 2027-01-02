#include "AssetBrowserAssetRow.h"

#include "../AssetBrowserLog.h"
#include "../Model/AssetBrowserIcons.h"
#include "AssetBrowserClipboard.h"
#include "AssetBrowserTexts.h"
#include "AssetBrowserRowHost.h"
#include "AssetBrowserRowToolTip.h"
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
#include <UiCore/Styles/CoreIcons.h>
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

// 타일·목록 칸 수치다(견본과 같다 — 타일 크기는 AssetTileMetrics).
constexpr Vec2 ListIconSize{16, 16};
// 목록 칸의 왼쪽 여백과 아이콘 뒤의 간격이다(UE SAssetListItem::GenerateWidgetForColumnNewStyle).
constexpr float AssetCellPadding = 8.0f;
constexpr float AssetCellGap = 6.0f;
// 이름 자리가 없는 타일에서 이름을 고치는 상자의 높이다.
constexpr float TileEditHeight = 19.0f;
// 카드와 썸네일 테두리다(UE ContentBrowser.AssetTileItem.AssetContent·AssetBorder).
constexpr float TileCornerRadius = 4.0f;
constexpr float TileBorderWidth = 2.0f;
// 카드의 그림자다(UE AssetTileItem.DropShadow의 자리 (3, 3, 4, 4)). 그 그림 파일은 볼 수 없어
// 번짐과 진하기는 근삿값이다.
constexpr ui::PaintBoxShadow TileShadow{
    .offset = {0.5f, 0.5f}, .blur = 2.33f, .color = {0.0f, 0.0f, 0.0f, 0.5f}};
// 폴더 타일의 안쪽 칸까지와, 폴더 그림까지의 여백이다(UE FolderImagePadding 2, 그림 둘레 5와 그
// 그림자 오른쪽·아래 2).
constexpr float FolderSlotInset = 2.0f;
constexpr float FolderPictureInset = 7.0f;
constexpr float FolderPictureShrink = 16.0f;
// 가장 작은 폴더 타일의 이름표다(UE TinyFolderTextBorder·GetTinyFolderNameWidth).
constexpr float FolderTagInset = 9.0f;
constexpr float FolderTagShrink = 20.0f;
constexpr Vec4 FolderTagPadding{4.0f, 2.0f, 4.0f, 2.0f};
constexpr LinearColor FolderTagFill{0.0f, 0.0f, 0.0f, 0.5f};
constexpr LinearColor FolderTagOutline{1.0f, 1.0f, 1.0f, 0.1f};
// 저장 안 된 표시다(UE SAssetThumbnail의 상태 막대 — StatusPadding·StatusBorderPadding·
// DefaultStatusSize, 바탕 AssetThumbnailStatusBar). 목록은 아이콘의 0.6배다(UE IconOverlaySize).
constexpr Vec2 StatusIconSize{16, 16};
constexpr float StatusBarInset = 4.0f;
constexpr float StatusBarPadding = 2.0f;
constexpr float StatusBarRadius = 2.0f;
constexpr float StatusBarOpacity = 0.75f;
constexpr Vec2 ListBadgeSize{ListIconSize.x * 0.6f, ListIconSize.y * 0.6f};
// 열 머리 없는 목록에서 형식 글자가 차지하는 폭 비율이다(에셋 선택기).
constexpr float BareTypeFraction = 0.35f;
constexpr ui::FontStyle NormalFont{ui::Typeface::Regular, ui::NormalFontSize};
// 이름과 타일의 형식 글이다(UE ContentBrowser.AssetTileViewNameFont·ClassNameFont — Regular 9·7).
// 목록의 이름도 같은 글꼴이다.
constexpr float AssetNameFontSize = 9.0f;
constexpr ui::FontStyle AssetNameFont{ui::Typeface::Regular, AssetNameFontSize};
constexpr ui::FontStyle TileTypeFont{ui::Typeface::Regular, 7.0f};

struct AssetTileGeometry {
    ui::Geometry card;
    ui::Geometry thumbnail;
};

AssetTileGeometry GetAssetTileGeometry(const ui::Geometry& slot) noexcept {
    const Vec2 cardSize{
        math::Max(0.0f, slot.size.x - 2 * AssetTileCardInset),
        math::Max(0.0f, slot.size.y - AssetTileCardInset - AssetTileCardInsetBottom)};
    const ui::Geometry card =
        slot.MakeChild(cardSize, {1, 0, 0, 1, AssetTileCardInset, AssetTileCardInset}, {}, {});
    return {card, card.MakeChild({cardSize.x, cardSize.x}, {1, 0, 0, 1, 0, 0}, {}, {})};
}

// 카드와 테두리의 색이다(UE SAssetTileItem::GetNameAreaBackgroundImage).
ui::ThemeSlot TileColor(bool selected, bool lifted) noexcept {
    if (selected) {
        return lifted ? ui::ThemeSlot::PrimaryHover : ui::ThemeSlot::Primary;
    }

    return lifted ? ui::ThemeSlot::Hover : ui::ThemeSlot::Secondary;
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

} // namespace

ui::TableRowStyle AssetListRowStyle() noexcept {
    ui::TableRowStyle style = ui::DefaultAlternatingTableRowStyle();
    style.selectedText = ui::ColorRef::FromTheme(ui::ThemeSlot::ForegroundInverted);
    return style;
}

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
         .fontSize = AssetNameFontSize,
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
    // 칸보다 긴 글은 목록에서는 가운데를 줄인다(UE MiddleEllipsis). 타일의 이름은 이름 자리가 찰
    // 때까지 단어 경계에서 줄을 바꾼 다음 끝을 줄인다.
    ui::TextLabel* name = label.Value()->Label();
    if (ready) {
        ready =
            ui::EnableEllipsis(*name, allocator_, shaper, AssetNameFontSize,
                               tile ? ui::TextOverflow::MultiLineEnd : ui::TextOverflow::Middle);
    }

    if (ready && tile) {
        ready = name->EnableIdentifierBreaks();
    }

    if (ready) {
        ready = ui::EnableEllipsis(*type.Value(), allocator_, shaper,
                                   tile ? TileTypeFont.size : NormalFont.size,
                                   tile ? ui::TextOverflow::End : ui::TextOverflow::Middle);
    }

    if (ready && !tile) {
        ready = ui::EnableEllipsis(*path.Value(), allocator_, shaper, ui::NormalFontSize,
                                   ui::TextOverflow::Middle);
    }

    // 목록의 형식·경로는 행의 글자색이다(선택하면 함께 어두워진다). 타일은 UpdateTileLook이 정한다.
    type.Value()->SetColor(ui::ColorRef{ui::ColorSource::Foreground});
    path.Value()->SetColor(ui::ColorRef{ui::ColorSource::Foreground});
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

    if (ready && tile) {
        ready = MakeFolderTag();
    }

    if (ready) {
        ready = MakeUnsavedBadge();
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
    UpdateTileLook();
    return Result<void>::Success();
}

Result<void> AssetBrowserAssetRow::MakeFolderTag() noexcept {
    auto tag = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!tag || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    label.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White));
    auto ready = ui::EnableEllipsis(*label.Value(), allocator_, view_.Shaper(), ui::SmallFontSize);
    if (ready) {
        ready = tag.Value()->SetPadding(FolderTagPadding);
    }

    if (ready) {
        ready = tag.Value()->SetStyleBrush(
            ui::StyleBrush::RoundedBox(FolderTagFill, TileCornerRadius, FolderTagOutline, 1.0f));
    }

    if (ready) {
        ready = tag.Value()->TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(tag.Value());
    }

    if (!ready) {
        return ready;
    }

    tag.Value()->SetVisibility(ui::Visibility::Collapsed);
    folderTag_ = Move(tag.Value());
    folderTagLabel_ = Move(label.Value());
    return Result<void>::Success();
}

Result<void> AssetBrowserAssetRow::MakeUnsavedBadge() noexcept {
    const bool tile = mode_ == AssetBrowserViewMode::Tiles;
    const Vec2 size = tile ? StatusIconSize : ListBadgeSize;
    auto badge = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!badge) {
        return Result<void>::Failure(badge.Error());
    }

    badge.Value()->SetDesiredSize(size);
    auto ready = badge.Value()->SetStyleBrush(
        ui::StyleBrush::Svg(ui::icons::UnsavedBadge, size, ui::ThemeSlot::White));
    SharedPtr<ui::Frame> shown = Move(badge.Value());
    if (ready && tile) {
        auto bar = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
        if (!bar) {
            return Result<void>::Failure(bar.Error());
        }

        ui::StyleBrush fill = ui::StyleBrush::RoundedBox(ui::ThemeSlot::Panel, StatusBarRadius);
        fill.opacity = StatusBarOpacity;
        ready = bar.Value()->SetStyleBrush(fill);
        if (ready) {
            ready = bar.Value()->SetPadding(
                {StatusBarPadding, StatusBarPadding, StatusBarPadding, StatusBarPadding});
        }

        if (ready) {
            ready = bar.Value()->TryAddChild(shown);
        }

        shown = Move(bar.Value());
    }

    if (ready) {
        ready = TryAddChild(shown);
    }

    if (!ready) {
        return ready;
    }

    shown->SetVisibility(ui::Visibility::Collapsed);
    unsaved_ = Move(shown);
    return Result<void>::Success();
}

void AssetBrowserAssetRow::RefreshUnsaved() noexcept {
    const bool unsaved = view_.IsUnsaved(asset_);
    if (unsaved_ && unsaved != ShowsUnsaved()) {
        unsaved_->SetVisibility(unsaved ? ui::Visibility::HitTestInvisible
                                        : ui::Visibility::Collapsed);
        InvalidateLayout();
    }
}

bool AssetBrowserAssetRow::ShowsUnsaved() const noexcept {
    return unsaved_ && unsaved_->GetVisibility() != ui::Visibility::Collapsed;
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
    asset_ = values.asset;
    RefreshUnsaved();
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

    SyncCaption();
    // 다시 달면 열려 있던 툴팁이 새 항목의 것으로 바뀐다.
    if (bound) {
        bound =
            SetToolTipFactory(ui::Element::ToolTipFactory::CreateLambda([this]() noexcept {
                                  return MakeAssetRowToolTip(*this, allocator_, view_, item_.key);
                              }),
                              Text::FromValue(values.name));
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

    if (bound && folderTagLabel_ && values.folder) {
        bound = ui::BindPlainLabel(*folderTagLabel_, shaper, Text::FromValue(values.name),
                                   ui::SmallFontSize);
    }

    UpdateTileLook();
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

    const AssetTileMetrics metrics = AssetTileMetricsOf(view_.ThumbnailSize());
    const float side = isFolder ? metrics.thumbnail - FolderPictureShrink : metrics.icon;
    return thumbnail_->Show({.asset = asset,
                             .icon = ui::StyleBrush::Svg(icon, {side, side}, tint),
                             .tint = tint,
                             .hasStrip = !isFolder});
}

void AssetBrowserAssetRow::SyncCaption() noexcept {
    if (mode_ != AssetBrowserViewMode::Tiles) {
        return;
    }

    const bool hasCaption = AssetTileMetricsOf(view_.ThumbnailSize()).hasCaption;
    label_->SetVisibility(hasCaption || label_->IsInEditMode() ? ui::Visibility::Visible
                                                               : ui::Visibility::Collapsed);
    // 폴더 그림에는 형식 글이 없다(UE GetAssetClassLabelVisibility).
    type_->SetVisibility(hasCaption && !showsFolder_ ? ui::Visibility::HitTestInvisible
                                                     : ui::Visibility::Collapsed);
    folderTag_->SetVisibility(!hasCaption && showsFolder_ ? ui::Visibility::HitTestInvisible
                                                          : ui::Visibility::Collapsed);
}

void AssetBrowserAssetRow::ApplyThumbnailSize() noexcept {
    RowValues values;
    if (mode_ != AssetBrowserViewMode::Tiles || !initialized_ ||
        !FindRowValues(view_, item_.key, values)) {
        return;
    }

    SyncCaption();
    if (auto applied = ShowPicture(values.asset, values.icon, values.tint, values.folder);
        !applied) {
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
        UpdateTileLook();
    }
}

bool AssetBrowserAssetRow::IsLifted() const noexcept {
    return hoverCount_ != 0 || hint_.State() == ui::DropHintState::Active;
}

void AssetBrowserAssetRow::UpdateTileLook() noexcept {
    if (mode_ != AssetBrowserViewMode::Tiles || !label_) {
        return;
    }

    const bool bright = selected_ || IsLifted();
    label_->Label()->SetColor(bright ? ui::ColorRef::FromTheme(ui::ThemeSlot::White)
                                     : ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
    type_->SetColor(ui::ColorRef::FromTheme(bright ? ui::ThemeSlot::White : ui::ThemeSlot::Hover2));
    InvalidatePaint();
}

void AssetBrowserAssetRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        UpdateTileLook();
    }
}

void AssetBrowserAssetRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        UpdateTileLook();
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
    // 에셋 그림은 테두리 안쪽이고, 폴더 그림은 안쪽 칸의 가운데다.
    const float inset = showsFolder_ ? FolderPictureInset : TileBorderWidth;
    const float inner =
        math::Max(0.0f, side - (showsFolder_ ? FolderPictureShrink : 2 * TileBorderWidth));
    auto arranged = PlaceAssetCell(*thumbnail_, tile.thumbnail, {inset, inset}, {inner, inner});
    if (arranged) {
        arranged = ArrangeFolderTag(tile.thumbnail);
    }

    if (arranged && preview_) {
        arranged = PlaceAssetCell(*preview_, tile.thumbnail, {}, tile.thumbnail.size);
    }

    if (arranged) {
        constexpr float extent = StatusIconSize.y + 2 * StatusBarPadding;
        const float at = TileBorderWidth + StatusBarInset;
        arranged =
            PlaceAssetCell(*unsaved_, tile.thumbnail, {at, side - at - extent}, {extent, extent});
    }

    // 이름 자리가 없는 크기에서 고치는 이름은 썸네일 아래쪽에 겹친다.
    const bool hasCaption = HasVisibleCaption();
    const float nameHeight = hasCaption ? AssetTileNameHeight : TileEditHeight;
    const float nameTop = side + (hasCaption ? AssetTileCaptionTop : -nameHeight);
    const float textWidth = math::Max(0.0f, side - 2 * AssetTileCaptionPadding);
    if (arranged) {
        arranged = PlaceAssetCell(*label_, tile.card, {AssetTileCaptionPadding, nameTop},
                                  {textWidth, nameHeight});
    }

    if (arranged) {
        const float typeHeight = type_->GetDesiredSize().y;
        const float typeTop = nameTop + nameHeight + AssetTileTypeHeight - typeHeight;
        arranged = PlaceAssetCell(*type_, tile.card, {AssetTileCaptionPadding, typeTop},
                                  {textWidth, typeHeight});
    }

    return arranged;
}

Result<void> AssetBrowserAssetRow::ArrangeFolderTag(const ui::Geometry& thumbnail) noexcept {
    const float room = math::Max(0.0f, thumbnail.size.x - FolderTagShrink);
    const Vec2 desired = folderTag_->GetDesiredSize();
    const Vec2 size{math::Min(desired.x, room), desired.y};
    return PlaceAssetCell(
        *folderTag_, thumbnail,
        {FolderTagInset + (room - size.x) * 0.5f, (thumbnail.size.y - size.y) * 0.5f}, size);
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
        float padding = AssetCellPadding;
        ui::FontStyle font = NormalFont;
        if (column == AssetBrowserNameColumn) {
            padding += ListIconSize.x + AssetCellGap;
            font = AssetNameFont;
        } else if (column == AssetBrowserTypeColumn) {
            text = values.folder ? view.FolderTypeName() : view.TypeLabel(*values.type);
        } else {
            text = values.path;
        }

        if (auto shaped = shaper->ShapeStyled(label, text, font); !shaped) {
            return Result<float>::Failure(shaped.Error());
        }

        widest = math::Max(widest, padding + label.ComputeDesiredSize(1).x);
    }

    return Result<float>::Success(widest);
}

Result<void> AssetBrowserAssetRow::ArrangeListBadge(const ui::Geometry& row, Vec2 at) noexcept {
    return PlaceAssetCell(*unsaved_, row, {at.x, at.y + ListIconSize.y - ListBadgeSize.y},
                          ListBadgeSize);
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
    float x = name.x + AssetCellPadding;
    auto arranged = PlaceAssetCell(*icon_, geometry, {x, middle(ListIconSize.y)}, ListIconSize);
    if (arranged) {
        arranged = ArrangeListBadge(geometry, {x, middle(ListIconSize.y)});
    }

    x += ListIconSize.x + AssetCellGap;
    const float nameRight = name.x + name.width;
    const float labelWidth = nameRight > x ? nameRight - x : 0.0f;
    if (arranged) {
        arranged = PlaceAssetCell(*label_, geometry, {x, 0}, {labelWidth, geometry.size.y});
    }

    type_->SetVisibility(type.visible ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    path_->SetVisibility(path.visible ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    if (arranged && type.visible) {
        arranged = PlaceAssetCell(
            *type_, geometry, {type.x + AssetCellPadding, middle(type_->GetDesiredSize().y)},
            {math::Max(0.0f, type.width - AssetCellPadding), type_->GetDesiredSize().y});
    }

    if (arranged && path.visible) {
        arranged = PlaceAssetCell(
            *path_, geometry, {path.x + AssetCellPadding, middle(path_->GetDesiredSize().y)},
            {math::Max(0.0f, path.width - AssetCellPadding), path_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> AssetBrowserAssetRow::ArrangeBareRow(const ui::Geometry& geometry) noexcept {
    // 열 머리가 없는 목록(에셋 선택기 — UE SAssetListItem): [아이콘 + 이름 | 형식]이고 형식은
    // 오른쪽 몫(BareTypeFraction)이다.
    const auto middle = [&](float height) noexcept { return (geometry.size.y - height) * 0.5f; };
    const float typeWidth = math::Max(0.0f, geometry.size.x * BareTypeFraction - AssetCellPadding);
    const float typeLeft = geometry.size.x - typeWidth - AssetCellPadding;
    float x = AssetCellPadding;
    auto arranged = PlaceAssetCell(*icon_, geometry, {x, middle(ListIconSize.y)}, ListIconSize);
    if (arranged) {
        arranged = ArrangeListBadge(geometry, {x, middle(ListIconSize.y)});
    }

    x += ListIconSize.x + AssetCellGap;
    const float labelWidth =
        typeLeft - AssetCellPadding > x ? typeLeft - AssetCellPadding - x : 0.0f;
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
    // 목록 행의 바탕은 목록이 칠한다.
    return mode_ == AssetBrowserViewMode::Tiles ? PaintTile(list, layer) : Result<void>::Success();
}

Result<void> AssetBrowserAssetRow::PaintTile(ui::PaintList& list, int32 layer) const noexcept {
    const auto tile = GetAssetTileGeometry(GetGeometry());
    const auto paint = [&](const ui::Geometry& area, ui::ThemeSlot fill) noexcept {
        return list.TryAddBrush(area,
                                ui::StyleBrush::RoundedBox(fill, TileCornerRadius)
                                    .Resolve(list.Theme(), list.ColorContext()),
                                LinearColor{1, 1, 1, 1}, layer);
    };
    // 폴더는 평소에 바탕이 없다.
    const bool lifted = IsLifted();
    if (showsFolder_ && !selected_ && !lifted) {
        return Result<void>::Success();
    }

    auto painted = list.TryAddBoxShadow(
        tile.card, {TileCornerRadius, TileCornerRadius, TileCornerRadius, TileCornerRadius},
        TileShadow, layer);
    // 이름이 없는 가장 작은 에셋 타일은 테두리만 바뀐다.
    if (painted && (showsFolder_ || HasVisibleCaption())) {
        painted = paint(tile.card, TileColor(selected_, lifted));
    }

    if (!painted) {
        return painted;
    }

    if (!showsFolder_) {
        return paint(tile.thumbnail, ui::ThemeSlot::Recessed);
    }

    const float side = math::Max(0.0f, tile.thumbnail.size.x - 2 * FolderSlotInset);
    return paint(tile.thumbnail.MakeChild({side, side},
                                          {1, 0, 0, 1, FolderSlotInset, FolderSlotInset}, {}, {}),
                 ui::ThemeSlot::Panel);
}

ui::DragOverReply AssetBrowserAssetRow::OnDragOver(const ui::DragEvent& event) noexcept {
    const ui::DragOverReply reply = hint_.Set(*this, view_.DragOverFolder(item_.key, event));
    UpdateTileLook();
    return reply;
}

void AssetBrowserAssetRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    UpdateTileLook();
    view_.LeaveFolder(event);
}

bool AssetBrowserAssetRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    UpdateTileLook();
    return view_.DropOnFolder(item_.key, event);
}

Result<void> AssetBrowserAssetRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    if (mode_ != AssetBrowserViewMode::Tiles) {
        return hint_.Paint(list, layer, GetGeometry());
    }

    // 놓을 수 있는 타일은 올린 모양이다(UE bDraggedOver). 에셋의 테두리는 그림 위에 그린다.
    if (showsFolder_) {
        return Result<void>::Success();
    }

    const auto tile = GetAssetTileGeometry(GetGeometry());
    const ui::ThemeSlot color = TileColor(selected_, IsLifted());
    ui::StyleBrush border =
        ui::StyleBrush::RoundedBox(color, TileCornerRadius, color, TileBorderWidth);
    border.fill = ui::ColorRef::Specified({0, 0, 0, 0});
    return list.TryAddBrush(tile.thumbnail, border.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void AssetBrowserAssetRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

} // namespace rocks::editor
