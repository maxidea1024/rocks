#include "ActorLabelEdit.h"
#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
bool WorldSettings::CanEdit(const EditQuery& query) const noexcept {
    return Actor::CanEdit(query) && detail::CanEditLockedLabelActor(query);
}
#endif

} // namespace rocks
