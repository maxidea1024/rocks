#include "AnimationCompositionParentDocument.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

bool AnimationCompositionParentDocument::Contains(ObjectHandle object) const noexcept {
    ObjectRegistry& registry = History().Registry();
    const ObjectAccessContext& access = History().Access();
    const auto state = object.IsNull() ? Result<ObjectLifecycle>::Failure(ErrorCode::NotFound)
                                       : registry.InspectLifecycle(access, object);
    if (!state || state.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    const auto outermost = registry.GetOutermost(access, object);
    return outermost && outermost.Value() == package_;
}

bool AnimationCompositionParentDocument::ConcernsPackages(
    Span<const AssetId> packages) const noexcept {
    bool isListed = packages.IsEmpty();
    for (const AssetId& package : packages) {
        isListed = isListed || package == asset_;
    }

    return isListed;
}

} // namespace rocks::editor
