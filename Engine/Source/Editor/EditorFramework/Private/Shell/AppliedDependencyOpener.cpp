#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <EditorFramework/Shell/AppliedAssetReader.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

AppliedDependencyOpener::AppliedDependencyOpener(EditorPackageSet& packages, uint64& opens,
                                                 AppliedAssetReader* applied, AssetId self) noexcept
    : packages_(packages), opened_(packages, opens), applied_(applied), self_(self) {
}

Result<ObjectHandle> AppliedDependencyOpener::Open(AssetId id, AssetDiagnostic* failure) noexcept {
    if (applied_ != nullptr && !(id == self_)) {
        auto applied = applied_->OpenApplied(id);
        if (!applied) {
            if (failure != nullptr) {
                failure->error = applied.Error();
            }

            return applied;
        }

        if (!applied.Value().IsNull()) {
            return applied;
        }
    }

    return opened_.Open(id, failure);
}

PackageBulkSource* AppliedDependencyOpener::BulkSource(AssetId id) noexcept {
    return opened_.BulkSource(id);
}

Result<ObjectHandle> AppliedDependencyOpener::Substitute(ObjectHandle asset) noexcept {
    using Outcome = Result<ObjectHandle>;
    if (applied_ == nullptr) {
        return Outcome::Success(asset);
    }

    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext access = packages_.Access();
    AssetId id;
    {
        auto outermost = registry.GetOutermost(access, asset);
        if (!outermost) {
            return outermost;
        }

        auto package = registry.Resolve<Package>(access, outermost.Value());
        auto pointer = package ? package.Value().Get() : Result<Package*>::Failure(package.Error());
        if (!pointer) {
            return Outcome::Failure(pointer.Error());
        }

        id = pointer.Value()->Id();
    }

    if (id == self_) {
        return Outcome::Success(asset);
    }

    auto applied = applied_->OpenApplied(id);
    if (!applied) {
        return applied;
    }

    return applied.Value().IsNull() ? Outcome::Success(asset)
                                    : registry.FindChild(access, applied.Value(), StringView());
}

} // namespace rocks::editor
