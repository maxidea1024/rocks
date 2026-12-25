#include "SkeletonThumbnail.h"

#include <Core/Math/Color.h>
#include <EditorViewport/MeshThumbnail.h>

namespace rocks::editor {

namespace {

// 뼈의 색이다(UE FAssetTypeActions_Skeleton의 종류 색).
constexpr Color SkeletonBoneColor(105, 181, 205);

} // namespace

Result<UniquePtr<AssetThumbnailJob>>
MakeSkeletonThumbnail(const AssetThumbnailArgs& args) noexcept {
    return MakeMeshThumbnail(args, {.mesh = args.subject,
                                    .kind = MeshThumbnailKind::Skeletal,
                                    .showsBones = true,
                                    .boneColor = SkeletonBoneColor});
}

Result<UniquePtr<AssetThumbnailJob>>
MakeAnimationThumbnail(const AssetThumbnailArgs& args) noexcept {
    return MakeMeshThumbnail(
        args, {.mesh = args.subject, .kind = MeshThumbnailKind::Skeletal, .animation = args.asset});
}

} // namespace rocks::editor
