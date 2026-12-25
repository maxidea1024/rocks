#include "StateTreeTemplateCollect.h"

#include <GameplayStateTree/StateTreeTemplateSet.h>
#include <StateTree/StateTreeCompiler.h>

namespace rocks {

Result<void> BuildStateTreeTemplates(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     ObjectHandle root, Allocator& allocator,
                                     Array<SharedPtr<const StateTreeTemplate>>& out) noexcept {
    return CollectStateTreeTemplates(root, out, [&](ObjectHandle asset) noexcept {
        return BuildStateTreeTemplate(assets, access, asset, allocator);
    });
}

} // namespace rocks
