#include "StateTreeTemplateCollect.h"

#include <GameplayStateTree/StateTreeTemplateSet.h>
#include <StateTree/StateTreeCompiler.h>

namespace rocks {

Result<void> BuildStateTreeTemplates(ObjectRegistry& assets, const ObjectAccessContext& access,
                                     ObjectHandle root, Allocator& allocator,
                                     Array<SharedPtr<const StateTreeTemplate>>& out) noexcept {
    const auto collected = CollectStateTreeTemplates(root, out, [&](ObjectHandle asset) noexcept {
        return BuildStateTreeTemplate(assets, access, asset, allocator);
    });
    return collected ? Result<void>::Success() : Result<void>::Failure(collected.Error());
}

} // namespace rocks
