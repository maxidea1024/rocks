#include "CopyUnsavedBulks.h"

#include "../IgnisAllocator.h"
#include "ExtractGameLane.h"

#include <Core/Containers/Array.h>

namespace rocks::bake_extract {

Result<void> CopyUnsavedBulks(ExtractGameLane& lane, ExtractJobKind kind,
                              Span<bake_bulk::BakeBulk* const> bulks) noexcept {
    Array<bake_bulk::BakeBulk*> unsaved(detail::IgnisAllocator());
    for (bake_bulk::BakeBulk* bulk : bulks) {
        if (bulk->state != bake_bulk::BakeBulkState::Unsaved) {
            continue;
        }

        if (auto pushed = unsaved.TryPushBack(bulk); !pushed) {
            return pushed;
        }
    }

    return lane.RunEach(kind, unsaved.Size(), [&](ExtractGame& game, usize index) noexcept {
        return bake_bulk::CopyBakeBulk(game.packages, *unsaved[index]);
    });
}

} // namespace rocks::bake_extract
