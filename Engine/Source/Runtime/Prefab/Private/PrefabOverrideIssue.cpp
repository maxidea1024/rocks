#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabOverrideIssue.h>

namespace rocks {

bool IsPrefabCookedRejectedIssue(AssetDiagnosticCode code) noexcept {
    return code == AssetDiagnosticCode::PrefabOverrideOrphaned ||
           code == AssetDiagnosticCode::PrefabOverrideTypeMismatch ||
           code == AssetDiagnosticCode::PrefabOverrideNeedsReview ||
           code == AssetDiagnosticCode::PrefabAddedNodeParentMissing ||
           code == AssetDiagnosticCode::PrefabAliasCollision;
}

} // namespace rocks
