// Target Layers의 줄에 있는 그림(Docs/Design/Terrain 8.10.5절).
#include "TerrainLayerThumbnail.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "../../TerrainEditorLog.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerText.h"

#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnail.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr ui::VectorImageKey ThumbnailHeight = ui::VectorImageKey::FromPath("Terrain/TargetHeight");
constexpr ui::VectorImageKey ThumbnailVisibility =
    ui::VectorImageKey::FromPath("Terrain/Visibility");
constexpr ui::VectorImageKey ThumbnailWeight = ui::VectorImageKey::FromPath("Terrain/TargetWeight");
constexpr ui::VectorImageKey ThumbnailUnknown =
    ui::VectorImageKey::FromPath("Terrain/TargetUnknown");
constexpr ui::VectorImageKey ThumbnailRegular =
    ui::VectorImageKey::FromPath("Terrain/ActionRegular");
constexpr ui::VectorImageKey ThumbnailInverse =
    ui::VectorImageKey::FromPath("Terrain/ActionInverse");

constexpr float ThumbnailCorner = 4.0f;
constexpr float ThumbnailIconSize = 32.0f;
// 섞기 묶음의 띠다.
constexpr float ThumbnailStripHeight = 3.0f;
// 지금 하는 일의 표시와 그 바탕이다.
constexpr float ThumbnailActionSize = 12.0f;
constexpr float ThumbnailActionBox = 16.0f;
constexpr float ThumbnailActionCorner = 3.0f;
constexpr float ThumbnailActionOpacity = 0.85f;

} // namespace

TerrainLayerThumbnail::TerrainLayerThumbnail(Allocator& allocator,
                                             SharedPtr<TerrainLayerCommands> commands,
                                             TerrainLayerTarget target, Name layer) noexcept
    : ui::Overlay(allocator), allocator_(allocator), commands_(Move(commands)), target_(target),
      layer_(layer), action_(*this, TerrainLayerAction::None), showsUsage_(*this, false) {
    action_.Assign(ui::Bindable<TerrainLayerAction>(Delegate<TerrainLayerAction()>::CreateLambda(
        [this]() noexcept { return commands_->Action(layer_, *this); })));
    if (target_ == TerrainLayerTarget::Weight) {
        showsUsage_.Assign(ui::Bindable<bool>(
            Delegate<bool()>::CreateLambda([this]() noexcept { return commands_->ShowsUsage(); })));
    }
}

TerrainLayerThumbnail::~TerrainLayerThumbnail() noexcept = default;

Result<void> TerrainLayerThumbnail::Sync(const TerrainLayerEntry& entry) noexcept {
    layerInfo_ = entry.layerInfo;
    isKnown_ = entry.isInMaterial;
    usageColor_ = entry.usageColor;
    groupColor_ = TerrainLayerGroupColor(entry);
    InvalidatePaint();
    if (auto made = MakePicture(); !made) {
        return made;
    }

    ShowPreview(entry);
    const Text toolTip = TerrainLayerToolTip(entry);
    return toolTip.IsEmpty()
               ? SetToolTipFactory({})
               : ui::SetTextToolTip(*this, allocator_, commands_->RowUi().shaper, toolTip);
}

Result<void> TerrainLayerThumbnail::MakePicture() noexcept {
    if (picture_ || target_ != TerrainLayerTarget::Weight) {
        return Result<void>::Success();
    }

    auto picture = SharedPtr<editor::AssetThumbnail>::TryMake(allocator_, allocator_,
                                                              commands_->RowUi().assets.thumbnails);
    if (!picture) {
        return Result<void>::Failure(picture.Error());
    }

    // Layer Usage 보기에서는 표시 색이 그림을 대신한다.
    auto made =
        picture.Value()->BindVisibility(Delegate<ui::Visibility()>::CreateLambda([this]() noexcept {
            return showsUsage_.Get() ? ui::Visibility::Hidden : ui::Visibility::HitTestInvisible;
        }));
    if (made) {
        made = TryAddChild(picture.Value());
    }

    if (made) {
        picture_ = Move(picture.Value());
    }

    return made;
}

void TerrainLayerThumbnail::ShowPreview(const TerrainLayerEntry& entry) noexcept {
    if (!picture_) {
        return;
    }

    const bool isKept = commands_->ShowsPreviews() && preview_ && preview_->IsValid() &&
                        previewSource_ == entry.material;
    ErrorCode error = ErrorCode::None;
    if (!isKept) {
        auto acquired = commands_->AcquirePreview(entry);
        error = acquired ? ErrorCode::None : acquired.Error();
        preview_ = acquired ? Move(acquired.Value()) : SharedPtr<DerivedAssetUse>{};
        previewSource_ = entry.material;
    }

    const Vec2 size{ThumbnailIconSize, ThumbnailIconSize};
    auto shown = picture_->Show(
        {.asset = Preview(), .icon = ui::StyleBrush::Svg(Icon(), size, ui::ThemeSlot::Foreground)});
    if (error == ErrorCode::None && !shown) {
        error = shown.Error();
    }

    if (commands_->NotePreviewResult(layer_, error)) {
        Log::Warning(LogTerrainEditor,
                     "The thumbnail of terrain paint layer {Layer} cannot be drawn: {Error}",
                     entry.name.View(), ErrorCodeName(error));
    }
}

AssetId TerrainLayerThumbnail::Preview() const noexcept {
    return preview_ ? preview_->Id() : AssetId{};
}

ui::VectorImageKey TerrainLayerThumbnail::Icon() const noexcept {
    switch (target_) {
    case TerrainLayerTarget::Height:
        return ThumbnailHeight;
    case TerrainLayerTarget::Visibility:
        return ThumbnailVisibility;
    case TerrainLayerTarget::Weight:
        break;
    }

    return isKnown_ ? ThumbnailWeight : ThumbnailUnknown;
}

Vec2 TerrainLayerThumbnail::ComputeDesiredSize(float) const noexcept {
    return {Size, Size};
}

Result<void> TerrainLayerThumbnail::PaintAt(ui::PaintList& list, int32 layer,
                                            const ui::StyleBrush& brush, const Vec2& at,
                                            const Vec2& size) const noexcept {
    return list.TryAddBrush(GetGeometry().MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}),
                            brush.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

Result<void> TerrainLayerThumbnail::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const Vec2 whole{Size, Size};
    const bool showsColor = showsUsage_.Get();
    auto painted = PaintAt(
        list, layer,
        showsColor ? ui::StyleBrush::RoundedBox(usageColor_, ThumbnailCorner, usageColor_, 0)
                   : ui::StyleBrush::RoundedBox(ui::ThemeSlot::Recessed, ThumbnailCorner),
        {}, whole);
    // 칠 layer의 종류 그림은 썸네일 칸이 그린다.
    if (!painted || showsColor || picture_) {
        return painted;
    }

    const Vec2 size{ThumbnailIconSize, ThumbnailIconSize};
    return PaintAt(list, layer, ui::StyleBrush::Svg(Icon(), size, ui::ThemeSlot::Foreground),
                   (whole - size) * 0.5f, size);
}

Result<void> TerrainLayerThumbnail::OnPaintOverlay(ui::PaintList& list,
                                                   int32 layer) const noexcept {
    Result<void> painted = Overlay::OnPaintOverlay(list, layer);
    if (painted && groupColor_) {
        painted = PaintAt(list, layer, ui::StyleBrush::Color(*groupColor_),
                          {0, Size - ThumbnailStripHeight}, {Size, ThumbnailStripHeight});
    }

    const TerrainLayerAction action = action_.Get();
    if (!painted || action == TerrainLayerAction::None) {
        return painted;
    }

    // 그림의 색과 섞이지 않게 바탕을 깐다. 띠는 가리지 않는다.
    const Vec2 box{ThumbnailActionBox, ThumbnailActionBox};
    const Vec2 corner{Size - box.x, Size - box.y - ThumbnailStripHeight};
    ui::StyleBrush back =
        ui::StyleBrush::RoundedBox(ui::ThemeSlot::Background, ThumbnailActionCorner);
    back.opacity = ThumbnailActionOpacity;
    painted = PaintAt(list, layer, back, corner, box);
    if (!painted) {
        return painted;
    }

    const Vec2 size{ThumbnailActionSize, ThumbnailActionSize};
    return PaintAt(list, layer,
                   ui::StyleBrush::Svg(action == TerrainLayerAction::Inverse ? ThumbnailInverse
                                                                             : ThumbnailRegular,
                                       size, ui::ThemeSlot::White),
                   corner + (box - size) * 0.5f, size);
}

ui::PointerReply TerrainLayerThumbnail::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const bool isOpening =
        event.type == ui::PointerEventType::Down && event.clickCount == 2 &&
        (event.source == ui::PointerSource::Touch || event.button == input::MouseButton::Left);
    if (!isOpening || layerInfo_.IsNull()) {
        return Overlay::OnPointerEvent(event);
    }

    commands_->OpenInfo(layerInfo_);
    return {.handled = true};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
