#include "InspectorAssetThumbnail.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>

#include "../InspectorAssetLookup.h"
#include "../InspectorLog.h"

namespace rocks::editor {

namespace {

// UE 에셋 칸 썸네일 크기와 테두리다(SPropertyEditorAsset.h ThumbnailSize 48, StarshipStyle
// PropertyEditor.AssetThumbnailBorder·AssetThumbnailBorderHovered).
constexpr Vec2 ThumbnailSize{48.0f, 48.0f};
constexpr Vec2 ThumbnailIconSize{32.0f, 32.0f};
constexpr float ThumbnailRadius = 4.0f;
constexpr float ThumbnailBorder = 1.0f;
constexpr uint8 ThumbnailOpenClicks = 2;

// 그림 위에 놓는 테두리다(속은 비었다).
ui::StyleBrush BorderBrush(bool isHovered) noexcept {
    ui::StyleBrush brush = ui::StyleBrush::RoundedBox(
        LinearColor{0.0f, 0.0f, 0.0f, 0.0f}, ThumbnailRadius, LinearColor{}, ThumbnailBorder);
    brush.outlineColor =
        ui::ColorRef::FromTheme(isHovered ? ui::ThemeSlot::Hover2 : ui::ThemeSlot::InputOutline);
    return brush;
}

} // namespace

InspectorAssetThumbnail::InspectorAssetThumbnail(Allocator& allocator,
                                                 SharedPtr<InspectorAssetMenu> menu) noexcept
    : Overlay(allocator), menu_(Move(menu)) {
}

InspectorAssetThumbnail::~InspectorAssetThumbnail() noexcept = default;

Result<SharedPtr<InspectorAssetThumbnail>>
InspectorAssetThumbnail::Make(Allocator& allocator,
                              const SharedPtr<InspectorAssetMenu>& menu) noexcept {
    using Out = Result<SharedPtr<InspectorAssetThumbnail>>;
    auto made = SharedPtr<InspectorAssetThumbnail>::TryMake(allocator, allocator, menu);
    if (!made) {
        return made;
    }

    if (auto built = made.Value()->Build(allocator); !built) {
        return Out::Failure(built.Error());
    }

    return made;
}

Result<void> InspectorAssetThumbnail::Build(Allocator& allocator) noexcept {
    auto picture =
        SharedPtr<AssetThumbnail>::TryMake(allocator, allocator, menu_->Context().thumbnails);
    auto background = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto border = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!picture || !background || !border) {
        return Result<void>::Failure(!picture      ? picture.Error()
                                     : !background ? background.Error()
                                                   : border.Error());
    }

    picture_ = Move(picture.Value());
    border_ = Move(border.Value());
    ui::Frame& back = *background.Value();
    border_->SetVisibility(ui::Visibility::HitTestInvisible);
    back.SetDesiredSize(ThumbnailSize + Vec2(ThumbnailBorder, ThumbnailBorder) * 2.0f);
    Result<void> built =
        back.SetStyleBrush(ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, ThumbnailRadius));
    if (built) {
        built =
            back.SetPadding({ThumbnailBorder, ThumbnailBorder, ThumbnailBorder, ThumbnailBorder});
    }

    if (built) {
        built = back.TryAddChild(picture_);
    }

    if (built) {
        built = border_->SetStyleBrush(BorderBrush(false));
    }

    if (built) {
        built = TryAddChild(background.Value());
    }

    if (built) {
        built = TryAddChild(border_);
    }

    if (built) {
        Refresh();
    }

    return built;
}

void InspectorAssetThumbnail::Refresh() noexcept {
    const InspectorAssetContext context = menu_->Context();
    AssetThumbnailContent content;
    if (menu_->HasValue() && AssetLookupOpen(context)) {
        content.asset = menu_->Read().asset;
        const auto entry = context.assets->Service().Index().FindById(content.asset);
        const AssetKindDesc* kind =
            entry && context.kinds != nullptr ? context.kinds->Find(entry.Value()->type) : nullptr;
        if (kind != nullptr && !kind->icon.IsNull()) {
            content.icon = ui::StyleBrush::Svg(kind->icon, ThumbnailIconSize, kind->tint);
            content.tint = kind->tint;
            content.hasStrip = true;
        }
    }

    if (auto shown = picture_->Show(content); !shown) {
        menu_->Warn("show the thumbnail of", shown.Error());
    }
}

void InspectorAssetThumbnail::SetBorder(bool isHovered) noexcept {
    if (auto set = border_->SetStyleBrush(BorderBrush(isHovered)); !set) {
        menu_->Warn("highlight the thumbnail of", set.Error());
    }
}

void InspectorAssetThumbnail::OnMouseEnter(uint32 user) noexcept {
    Overlay::OnMouseEnter(user);
    SetBorder(true);
}

void InspectorAssetThumbnail::OnMouseLeave(uint32 user) noexcept {
    Overlay::OnMouseLeave(user);
    SetBorder(false);
}

ui::PointerReply InspectorAssetThumbnail::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (event.type == ui::PointerEventType::Down && event.button == input::MouseButton::Left &&
        event.clickCount >= ThumbnailOpenClicks && menu_->CanEdit()) {
        menu_->Edit();
        return {.handled = true};
    }

    return Overlay::OnPointerEvent(event);
}

} // namespace rocks::editor
