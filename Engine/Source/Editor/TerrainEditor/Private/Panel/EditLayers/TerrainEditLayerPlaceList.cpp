// 새 edit layer의 자리를 고르는 목록(Docs/Design/Terrain 8.11.4절).
#include "TerrainEditLayerPlaceList.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../../TerrainEditorLog.h"
#include "TerrainEditLayerPlaceRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks {

TerrainEditLayerPlaceList::TerrainEditLayerPlaceList(Allocator& allocator) noexcept
    : ui::Frame(allocator), allocator_(allocator), items_(allocator), rows_(allocator) {
}

TerrainEditLayerPlaceList::~TerrainEditLayerPlaceList() noexcept = default;

Result<void> TerrainEditLayerPlaceList::Initialize(Span<const TerrainEditLayerEntry> layers,
                                                   const Guid& placed,
                                                   const SharedPtr<ui::TextShaper>& shaper,
                                                   float fontSize) noexcept {
    if (!items_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    Optional<usize> found;
    for (const TerrainEditLayerEntry& entry : layers) {
        if (entry.layer == placed) {
            found = items_.Size();
        }

        Item item{.layer = entry.layer, .name = Text::FromValue(entry.nameText.View())};
        if (auto added = items_.TryPushBack(Move(item)); !added) {
            return added;
        }
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    placed_ = *found;
    index_ = placed_;
    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    for (usize index = 0; index < items_.Size(); ++index) {
        if (auto added = AddRow(*stack.Value(), index, shaper, fontSize); !added) {
            return added;
        }
    }

    return TryAddChild(stack.Value());
}

Result<void> TerrainEditLayerPlaceList::AddRow(ui::Element& stack, usize index,
                                               const SharedPtr<ui::TextShaper>& shaper,
                                               float fontSize) noexcept {
    auto row = SharedPtr<TerrainEditLayerPlaceRow>::TryMake(allocator_, allocator_, *this, index);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    auto made = row.Value()->Initialize(shaper, fontSize);
    if (made) {
        made = row.Value()->Sync();
    }

    if (made) {
        made = stack.TryAddChild(row.Value());
    }

    return made ? rows_.TryPushBack(row.Value()) : Move(made);
}

Text TerrainEditLayerPlaceList::NameAt(usize index) const noexcept {
    if (index >= items_.Size()) {
        return {};
    }

    if (index == index_) {
        return ui::BlankIfEmpty(items_[placed_].name);
    }

    // 나머지는 처음 차례 그대로다.
    const usize rest = index > index_ ? index - 1 : index;
    return ui::BlankIfEmpty(items_[rest >= placed_ ? rest + 1 : rest].name);
}

void TerrainEditLayerPlaceList::MoveTo(usize index) noexcept {
    if (index >= items_.Size() || index == index_) {
        return;
    }

    index_ = index;
    for (const SharedPtr<TerrainEditLayerPlaceRow>& row : rows_) {
        if (auto synced = row->Sync(); !synced) {
            Log::Error(LogTerrainEditor,
                       "The order of the edit layers could not be shown completely: {Error}",
                       ErrorCodeName(synced.Error()));
        }
    }
}

Guid TerrainEditLayerPlaceList::Target() const noexcept {
    return index_ == placed_ ? Guid{} : items_[index_].layer;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
