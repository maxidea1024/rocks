#include "AnimationClipSearch.h"

#include "AnimationClipFacts.h"
#include "AssetObject.h"

#include <AnimationTools/AnimationAdditiveTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::editor {

bool CouldUseAnimationClip(EditorPackageSet& packages, AssetId clip,
                           const AnimationClipNeeds& needs) noexcept {
    const auto skeleton = AssetOfObject(packages, needs.skeleton);
    if (clip.IsNull() || !skeleton) {
        return false;
    }

    if (packages.Find(clip) != nullptr) {
        // 이미 열려 있어 여는 일이 없다.
        const auto opened = OpenAssetObject(packages, clip);
        AnimationClipFacts facts;
        return opened && ReadAnimationClipFacts(packages, opened.Value(), facts) &&
               FindAnimationClipProblem(packages, facts, needs.skeleton) ==
                   AnimationClipProblem::None &&
               (!needs.additiveType || *needs.additiveType == facts.additiveType);
    }

    const AssetIndex* const index = packages.Index();
    const auto entry = index != nullptr
                           ? index->FindById(clip)
                           : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    if (!entry) {
        return false;
    }

    bool hasSkeleton = false;
    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        hasSkeleton = hasSkeleton || (dependency.asset == skeleton.Value() &&
                                      dependency.kind == PackageDependencyKind::Hard);
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (needs.additiveType && tag.key.View() == AnimationAdditiveTagKey) {
            return hasSkeleton &&
                   tag.value.View() == AnimationAdditiveTagValue(*needs.additiveType);
        }
    }

    return hasSkeleton;
}

} // namespace rocks::editor
