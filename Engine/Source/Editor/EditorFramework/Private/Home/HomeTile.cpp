#include "HomeTile.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/Brush.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 타일 바깥 여백(UE 항목 Padding 2)과 오른쪽·아래 그림자 자리(UE DropShadow 5 — 그리지 않는다,
// 11장 차이표)다.
constexpr float HomeTilePadding = 2.0f;
constexpr float HomeTileShadowSpace = 5.0f;
// 그림 칸(UE ThumbnailSize 102)과 바탕색(#474747), 기본 그림 크기다.
constexpr float HomeThumbnailSize = 102.0f;
constexpr uint32 HomeThumbnailRgba = 0x474747FF;
constexpr Vec2 HomeDefaultPictureSize{64, 64};
// 없는 경로의 그림 불투명도다(기본 그림의 White25와 같다).
constexpr float HomeMissingPictureOpacity = 0.25f;
// 둥근 모서리 반경(UE ProjectBrowser.ProjectTile 4)과 테두리 두께다.
constexpr float HomeTileRadius = 4.0f;
constexpr float HomeTileOutlineWidth = 1.0f;
// 이름 칸 안 여백(UE Padding 3)과 이름·버전 사이 간격(4)이다.
constexpr float HomeTileNamePadding = 3.0f;
constexpr float HomeTileVersionGap = 4.0f;
// 이름·버전 글(UE ProjectBrowser.ProjectTile.Font Regular 9)이다.
constexpr ui::FontStyle HomeTileFont{.typeface = ui::Typeface::Regular, .size = 9.0f};

ui::ColorRef SubduedColor() noexcept {
    return ui::ColorRef{.source = ui::ColorSource::SubduedForeground,
                        .slot = ui::ThemeSlot::White,
                        .value = LinearColor{1, 1, 1, 1}};
}

// 테두리만 있는 둥근 상자다(UE 투명 채움 + 1픽셀 외곽선).
ui::StyleBrush OutlineBrush(ui::ThemeSlot outline) noexcept {
    ui::StyleBrush brush =
        ui::StyleBrush::RoundedBox(outline, HomeTileRadius, outline, HomeTileOutlineWidth);
    brush.fill = ui::ColorRef::Specified(LinearColor{0, 0, 0, 0});
    return brush;
}

} // namespace

HomeTile::HomeTile(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

HomeTile::~HomeTile() noexcept = default;

Result<void> HomeTile::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    SharedPtr<ui::TextLabel>* labels[] = {&name_, &version_};
    for (SharedPtr<ui::TextLabel>* slot : labels) {
        auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        label.Value()->SetClipToBounds(true);
        if (auto added = TryAddChild(label.Value()); !added) {
            return added;
        }

        *slot = label.Value();
    }

    // 이름은 칸 폭에서 줄을 바꾼다(UE AutoWrapText).
    if (auto wrapped = name_->SetLayoutOptions(0, text::TextAlignment::Left, true); !wrapped) {
        return wrapped;
    }

    // 긴 이름은 대소문자·밑줄 경계에서도 바꾼다(UE FBreakIterator CamelCase).
    if (auto breaks = name_->EnableIdentifierBreaks(); !breaks) {
        return breaks;
    }

    initialized_ = true;
    ApplyTextColors();
    return Result<void>::Success();
}

Result<void> HomeTile::Bind(ui::TableItem item, const Content& content) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    missing_ = content.missing;
    picture_ = content.picture;
    image_ = content.image;
    ApplyTextColors();
    Result<void> bound = name_->BindText(content.name, shaper_, HomeTileFont);
    // 버전이 없는 타일은 그 줄을 접는다(UE STemplateTile). 빈 Text는 묶을 수 없다.
    const bool versioned = content.version.IsValid();
    version_->SetVisibility(versioned ? ui::Visibility::HitTestInvisible
                                      : ui::Visibility::Collapsed);
    if (bound && versioned) {
        bound = version_->BindText(content.version, shaper_, HomeTileFont);
    }

    if (!bound) {
        Log::Warning(LogEditorFramework, "Home tile {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

void HomeTile::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        ApplyTextColors();
        InvalidatePaint();
    }
}

void HomeTile::ApplyTextColors() noexcept {
    if (!initialized_) {
        return;
    }

    // 올리거나 고른 타일은 흰 글이다(UE GetProjectTileFontColor). 없는 경로는 흐리다.
    const ui::ColorRef dim = SubduedColor();
    const ui::ColorRef white = ui::ColorRef::FromTheme(ui::ThemeSlot::White);
    const bool active = IsHovered() || selected_;
    if (missing_) {
        name_->SetColor(dim);
        version_->SetColor(dim);
    } else if (active) {
        name_->SetColor(white);
        version_->SetColor(white);
    } else {
        name_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Foreground));
        version_->SetColor(SubduedColor());
    }
}

Vec2 HomeTile::ComputeDesiredSize(float) const noexcept {
    return {HomeTileWidth, HomeTileHeight};
}

Result<void> HomeTile::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float left = HomeTilePadding + HomeTileNamePadding;
    const float top = HomeTilePadding + HomeThumbnailSize + HomeTileNamePadding;
    const float width = HomeThumbnailSize - 2 * HomeTileNamePadding;
    const float bottom =
        geometry.size.y - HomeTilePadding - HomeTileShadowSpace - HomeTileNamePadding;
    const bool versioned = version_->GetVisibility() != ui::Visibility::Collapsed;
    const float versionHeight = versioned ? version_->GetDesiredSize().y : 0.0f;
    // 이름은 버전 줄을 뺀 높이 안에서 줄을 바꾼다(넘치면 칸 경계에서 자른다).
    const float versionRoom = versioned ? HomeTileVersionGap + versionHeight : 0.0f;
    const float nameRoom = bottom - top - versionRoom;
    const float nameHeight = name_->MeasureText(width).y;
    const float nameShown = nameHeight < nameRoom ? nameHeight : (nameRoom > 0 ? nameRoom : 0.0f);
    auto arranged = name_->ArrangeIfNeeded(
        geometry.MakeChild({width, nameShown}, {1, 0, 0, 1, left, top}, {}, {}));
    // 버전은 이름 칸 맨 아래에 붙는다(UE는 이름 slot이 남는 높이를 채운다).
    if (arranged && versioned) {
        arranged = version_->ArrangeIfNeeded(geometry.MakeChild(
            {width, versionHeight}, {1, 0, 0, 1, left, bottom - versionHeight}, {}, {}));
    }

    return arranged;
}

Box2<float> HomeTile::PictureRect() noexcept {
    return {{HomeTilePadding, HomeTilePadding},
            {HomeTilePadding + HomeThumbnailSize, HomeTilePadding + HomeThumbnailSize}};
}

Result<void> HomeTile::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    const LinearColor tint{1, 1, 1, 1};
    const float contentHeight = geometry.size.y - 2 * HomeTilePadding - HomeTileShadowSpace;
    const float nameHeight = contentHeight - HomeThumbnailSize;
    const auto place = [&geometry](Vec2 size, float x, float y) noexcept {
        return geometry.MakeChild(size, {1, 0, 0, 1, x, y}, {}, {});
    };

    // 그림 칸(위 모서리만 둥글다)과 가운데 기본 그림이다.
    ui::StyleBrush thumbnail =
        ui::StyleBrush::RoundedBox(LinearColor::FromSRGB(Color::FromPackedRGBA(HomeThumbnailRgba)),
                                   HomeTileRadius, LinearColor{0, 0, 0, 0}, 0.0f);
    thumbnail.cornerRadii = Vec4{HomeTileRadius, HomeTileRadius, 0, 0};
    auto painted = list.TryAddBrush(
        place({HomeThumbnailSize, HomeThumbnailSize}, HomeTilePadding, HomeTilePadding),
        thumbnail.Resolve(list.Theme(), list.ColorContext()), tint, layer);
    if (painted && image_ != ui::NoUiTexture) {
        // 프로젝트 썸네일은 칸을 채운다(UE DrawAs RoundedBox, CornerRadii 4·4·0·0).
        ui::Brush image = ui::Brush::RoundedBox(LinearColor{1, 1, 1, 1},
                                                Vec4{HomeTileRadius, HomeTileRadius, 0, 0},
                                                LinearColor{0, 0, 0, 0}, 0.0f);
        image.resource = image_;
        const LinearColor shade{1, 1, 1, missing_ ? HomeMissingPictureOpacity : 1.0f};
        painted = list.TryAddBrush(
            place({HomeThumbnailSize, HomeThumbnailSize}, HomeTilePadding, HomeTilePadding), image,
            shade, layer);
    } else if (painted) {
        // 주어진 그림은 자기 색 그대로, 로고는 글자 색이다.
        const bool ownPicture = !picture_.IsNull();
        const ui::ThemeSlot tone = ownPicture ? ui::ThemeSlot::White : ui::ThemeSlot::Foreground;
        const ui::StyleBrush picture =
            ui::StyleBrush::Svg(ownPicture ? picture_ : ui::icons::RocksLogo,
                                HomeDefaultPictureSize, missing_ ? ui::ThemeSlot::White25 : tone);
        const float offset = (HomeThumbnailSize - HomeDefaultPictureSize.x) * 0.5f;
        painted = list.TryAddBrush(
            place(HomeDefaultPictureSize, HomeTilePadding + offset, HomeTilePadding + offset),
            picture.Resolve(list.Theme(), list.ColorContext()), tint, layer);
    }

    // 이름 칸 바탕이다(UE ProjectBrowser.ProjectTile.NameAreaBackground·Hover·Selected·
    // SelectedHover — 아래 모서리만 둥글다).
    const bool hovered = IsHovered();
    ui::ThemeSlot nameSlot = ui::ThemeSlot::Header;
    if (selected_) {
        nameSlot = hovered ? ui::ThemeSlot::PrimaryHover : ui::ThemeSlot::Primary;
    } else if (hovered) {
        nameSlot = ui::ThemeSlot::Hover;
    }

    if (painted) {
        ui::StyleBrush nameArea = ui::StyleBrush::RoundedBox(nameSlot, HomeTileRadius);
        nameArea.cornerRadii = Vec4{0, 0, HomeTileRadius, HomeTileRadius};
        painted =
            list.TryAddBrush(place({HomeThumbnailSize, nameHeight}, HomeTilePadding,
                                   HomeTilePadding + HomeThumbnailSize),
                             nameArea.Resolve(list.Theme(), list.ColorContext()), tint, layer);
    }

    // 타일 전체 테두리다(UE ProjectBrowser.ProjectTile.Hover·Selected·SelectedHover 외곽선).
    if (painted && (hovered || selected_)) {
        ui::ThemeSlot outline = ui::ThemeSlot::Hover;
        if (selected_) {
            outline = hovered ? ui::ThemeSlot::PrimaryHover : ui::ThemeSlot::Primary;
        }

        painted = list.TryAddBrush(
            place({HomeThumbnailSize, contentHeight}, HomeTilePadding, HomeTilePadding),
            OutlineBrush(outline).Resolve(list.Theme(), list.ColorContext()), tint, layer + 1);
    }

    return painted;
}

void HomeTile::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        ApplyTextColors();
        InvalidatePaint();
    }
}

void HomeTile::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        ApplyTextColors();
        InvalidatePaint();
    }
}

} // namespace rocks::editor
