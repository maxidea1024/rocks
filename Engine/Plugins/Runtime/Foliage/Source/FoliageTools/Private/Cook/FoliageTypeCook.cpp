#include <FoliageTools/Cook/FoliageTypeCook.h>

#include <AssetDatabase/AssetIndex.h>
#include <Core/Error.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {

CookDependencyRule FoliageTypeCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry&, const TargetProfile&,
    const PackageDependencyEntry& dependency) const noexcept {
    return dependency.kind == PackageDependencyKind::Soft ? CookDependencyRule::Follow
                                                          : CookDependencyRule::Default;
}

Result<void> FoliageTypeCookProcessor::Cook(CookContext& context) const noexcept {
    return WriteCookedPackage(context, 0);
}

} // namespace rocks
