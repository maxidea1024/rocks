#include <SkeletonView/SkeletonViewFlag.h>

#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::editor {

bool IsSkeletonViewFlagSet(const SkeletonViewSettings& settings, SkeletonViewFlag flag) noexcept {
    switch (flag) {
    case SkeletonViewFlag::FlattenWhenFiltering:
        return settings.flattenWhenFiltering;
    case SkeletonViewFlag::HideParentsWhenFiltering:
        return settings.hideParentsWhenFiltering;
    case SkeletonViewFlag::MultiColorBones:
        return settings.multiColorBones;
    case SkeletonViewFlag::ShowBoneIndex:
        break;
    }

    return settings.showBoneIndex;
}

} // namespace rocks::editor
