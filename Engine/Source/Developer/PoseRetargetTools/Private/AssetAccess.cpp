#include "AssetAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::clip_retarget {

Result<ObjectHandle> OpenAnyAsset(EditorPackageSet& set, AssetId id, TypeId& type,
                                  AssetDiagnostic* failure) noexcept {
    auto package = set.Open(id, nullptr, failure);
    if (!package) {
        return package;
    }

    auto asset = set.Registry().FindChild(set.Access(), package.Value(), "");
    if (!asset) {
        return FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::None, asset.Error(), id);
    }

    auto opened = set.Registry().AcquireType(set.Access(), asset.Value());
    if (!opened) {
        return FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::None, opened.Error(), id);
    }

    type = opened.Value().Id();
    return asset;
}

Result<ObjectHandle> OpenAsset(EditorPackageSet& set, AssetId id, TypeId type,
                               AssetDiagnostic* failure) noexcept {
    TypeId found;
    auto opened = OpenAnyAsset(set, id, found, failure);
    if (!opened) {
        return opened;
    }

    return found == type ? Move(opened)
                         : FailAsset<ObjectHandle>(failure, AssetDiagnosticCode::TypeMismatch,
                                                   ErrorCode::TypeMismatch, id);
}

TypeId RetargetAssetType(ClipRetargetKind kind) noexcept {
    return kind == ClipRetargetKind::Composition ? GeneratedType<AnimationComposition>::Id()
                                                 : GeneratedType<AnimationClip>::Id();
}

} // namespace rocks::clip_retarget
