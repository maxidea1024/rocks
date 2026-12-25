#include <ShaderCompiler/DevelopmentMaterialFailures.h>

#include <Core/Move.h>

namespace rocks::shader {

Result<void> DevelopmentMaterialFailures::Add(StringView formatId, uint64 bundleId,
                                              ShaderBundleDropReason reason,
                                              Array<ShaderDiagnostic>&& diagnostics) noexcept {
    DevelopmentMaterialFailure failure(items_.GetAllocator());
    if (auto named = failure.formatId.TryAssign(formatId); !named) {
        return named;
    }

    failure.bundleId = bundleId;
    failure.reason = reason;
    failure.diagnostics = Move(diagnostics);
    return items_.TryPushBack(Move(failure));
}

const DevelopmentMaterialFailure*
DevelopmentMaterialFailures::Find(StringView formatId, uint64 bundleId) const noexcept {
    for (const DevelopmentMaterialFailure& failure : items_) {
        if (failure.bundleId == bundleId && failure.formatId.View() == formatId) {
            return &failure;
        }
    }

    return nullptr;
}

} // namespace rocks::shader
