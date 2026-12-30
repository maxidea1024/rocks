// 새 edit layer의 자리를 고르는 목록의 줄(Docs/Design/Terrain 8.11.4절).
#include "TerrainEditLayerPlaceRow.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../TerrainEditorLog.h"
#include "TerrainEditLayerDragOperation.h"
#include "TerrainEditLayerPlaceList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/DragOperation.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

namespace {

constexpr TextLiteral PlaceRowDragText = Loc("TerrainEditor.EditLayers.Place.Drag", "Move {Layer}");

constexpr Vec4 PlaceRowPadding{5.0f, 2.0f, 30.0f, 2.0f};
constexpr float PlaceRowCellGap = 10.0f;
constexpr float PlaceRowNameWidth = 150.0f;
constexpr Vec2 PlaceRowHandleSize{8.0f, 16.0f};

} // namespace

TerrainEditLayerPlaceRow::TerrainEditLayerPlaceRow(Allocator& allocator,
                                                   TerrainEditLayerPlaceList& list,
                                                   usize index) noexcept
    : TerrainLayerRowFrame(allocator), allocator_(allocator), list_(list), index_(index) {
}

TerrainEditLayerPlaceRow::~TerrainEditLayerPlaceRow() noexcept = default;

Result<void> TerrainEditLayerPlaceRow::Initialize(const SharedPtr<ui::TextShaper>& shaper,
                                                  float fontSize) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto cells = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto handle = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = ui::MakePlainLabel(allocator_, shaper, list_.NameAt(index_), fontSize);
    if (!cells || !handle || !label) {
        return Result<void>::Failure(!cells    ? cells.Error()
                                     : !handle ? handle.Error()
                                               : label.Error());
    }

    handle.Value()->SetDesiredSize(PlaceRowHandleSize);
    auto made = handle.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(
        ui::VectorImageKey::FromPath("Terrain/DragHandle"), PlaceRowHandleSize));
    if (made) {
        made = label.Value()->SetMinDesiredWidth(PlaceRowNameWidth);
    }

    if (made) {
        made = cells.Value()->SetSpacing(PlaceRowCellGap);
    }

    if (made) {
        made = cells.Value()->TryAddSlot(handle.Value(), {.alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = cells.Value()->TryAddSlot(label.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (made) {
        made = SetPadding(PlaceRowPadding);
    }

    if (made) {
        made = TryAddChild(cells.Value());
    }

    if (made) {
        shaper_ = shaper;
        fontSize_ = fontSize;
        label_ = label.Value();
        handle_ = handle.Value();
    }

    return made;
}

Result<void> TerrainEditLayerPlaceRow::Sync() noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    SyncHandle();
    label_->SetColor(ui::ColorRef::FromTheme(list_.IsPlaced(index_) ? ui::ThemeSlot::Foreground
                                                                    : ui::ThemeSlot::White25));
    return ui::BindPlainLabel(*label_, shaper_, list_.NameAt(index_), fontSize_);
}

void TerrainEditLayerPlaceRow::SyncHandle() noexcept {
    if (handle_) {
        handle_->SetVisibility(hovers_ != 0 && CanDragRow() ? ui::Visibility::Visible
                                                            : ui::Visibility::Hidden);
    }
}

void TerrainEditLayerPlaceRow::OnMouseEnter(uint32 user) noexcept {
    TerrainLayerRowFrame::OnMouseEnter(user);
    ++hovers_;
    SyncHandle();
}

void TerrainEditLayerPlaceRow::OnMouseLeave(uint32 user) noexcept {
    TerrainLayerRowFrame::OnMouseLeave(user);
    hovers_ -= hovers_ != 0 ? 1 : 0;
    SyncHandle();
}

// --- 누름과 끌기

void TerrainEditLayerPlaceRow::OnRowClicked() noexcept {
}

void TerrainEditLayerPlaceRow::OnRowMenu(const ui::PointerEvent&) noexcept {
}

bool TerrainEditLayerPlaceRow::CanDragRow() const noexcept {
    return list_.IsPlaced(index_);
}

SharedPtr<editor::EditorDragOperation> TerrainEditLayerPlaceRow::BeginRowDrag() noexcept {
    // 지형을 비워 두면 패널의 목록은 받지 않는다.
    auto drag = SharedPtr<TerrainEditLayerDragOperation>::TryMake(allocator_, shaper_, Guid{},
                                                                  list_.Placed());
    if (!drag) {
        Log::Warning(LogTerrainEditor, "The new edit layer could not be dragged: {Error}",
                     ErrorCodeName(drag.Error()));
        return {};
    }

    drag.Value()->SetLabel(PlaceRowDragText.Format({{"Layer", list_.NameAt(index_)}}));
    return drag.Value();
}

TerrainLayerRowFrame::DropPlace
TerrainEditLayerPlaceRow::FindDropPlace(const ui::DragOperation& drag) const noexcept {
    const auto* layer = ui::DragOperationCast<TerrainEditLayerDragOperation>(&drag);
    if (layer == nullptr || !(layer->TerrainGuid() == Guid{}) ||
        !(layer->Layer() == list_.Placed())) {
        return {};
    }

    // 제자리에 놓는 것도 받는다. 바뀌는 것이 없으므로 선은 보이지 않는다.
    return {.isAccepted = true,
            .isBelow = list_.IsPlaced(index_) ? Optional<bool>()
                                              : Optional<bool>(index_ > list_.PlacedIndex())};
}

void TerrainEditLayerPlaceRow::DropRow(const ui::DragOperation&) noexcept {
    list_.MoveTo(index_);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
