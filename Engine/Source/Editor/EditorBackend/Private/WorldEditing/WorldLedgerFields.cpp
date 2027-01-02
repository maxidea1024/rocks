#include "WorldLedgerFields.h"

#include <World/Actor.generated.h>
#include <World/Level.generated.h>

namespace rocks::editor::detail {

WorldLedgerFields::WorldLedgerFields() noexcept {
    fields_[0] = LedgerFieldOf<Level>("actors");
    fields_[1] = LedgerFieldOf<Actor>("components");
    fields_[2] = LedgerFieldOf<Actor>("rootComponent");
    fields_[3] = LedgerFieldOf<Level>("levelScript");
    fields_[4] = LedgerFieldOf<Level>("spawnedActors");
}

bool WorldLedgerFields::Contains(const Guid& field) const noexcept {
    for (const Guid& ledger : fields_) {
        if (ledger == field) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor::detail
