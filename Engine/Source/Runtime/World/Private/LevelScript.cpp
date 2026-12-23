#include "ActorLabelEdit.h"
#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
bool LevelScript::CanEdit(const EditQuery& query) const noexcept {
    return Actor::CanEdit(query) && detail::CanEditLockedLabelActor(query);
}
#endif

} // namespace rocks
