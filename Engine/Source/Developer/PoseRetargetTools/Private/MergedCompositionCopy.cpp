#include "MergedCompositionCopy.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::clip_retarget {

MergedCompositionCopy::MergedCompositionCopy(EditorPackageSet& set) noexcept : set_(&set) {
}

MergedCompositionCopy::~MergedCompositionCopy() {
    if (id_.IsNull()) {
        return;
    }

    if (auto closed = set_->Close(id_); !closed) {
        Log::Error(LogClipRetarget, "Cannot close the merged copy of a child composition: {}",
                   ErrorCodeName(closed.Error()));
    }
}

Result<void> MergedCompositionCopy::Make(ObjectHandle child, AssetDiagnostic* failure) noexcept {
    const auto id = AssetId::TryNew();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    // 파일을 만들지 않는 자리다. id가 이름이라 다른 에셋과 겹치지 않는다.
    const auto name = TryFormat(set_->Registry().ObjectAllocator(), "/Game/Merged_{}", id.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto path = set_->Layout().ParsePath(name.Value().View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto package = set_->Create(path.Value(), RetargetAssetType(ClipRetargetKind::Composition),
                                id.Value(), failure);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    id_ = id.Value();
    auto made = set_->Registry().FindChild(set_->Access(), package.Value(), "");
    return made ? Fill(child, made.Value()) : Result<void>::Failure(made.Error());
}

Result<void> MergedCompositionCopy::Fill(ObjectHandle child, ObjectHandle made) noexcept {
    ObjectRegistry& registry = set_->Registry();
    Array<AnimationCompositionDiagnostic> issues(registry.ObjectAllocator());
    auto step = MergeChildAnimationComposition(registry, set_->Access(), child, made, issues);
    if (!step) {
        return step;
    }

    // 쓸 수 없는 바꾸기를 부모의 클립으로 바꿔 넣지 않는다.
    if (!issues.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 합치는 계산이 쓰지 않는 자식의 것이다.
    return ReadAsset<AnimationComposition>(
        *set_, child, [&](const AnimationComposition& from) noexcept {
            return EditAsset<AnimationComposition>(
                *set_, made, [&](AnimationComposition& to) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                    auto copied = to.previewMesh.TryAssign(from.previewMesh);
#else
                    auto copied = Result<void>::Success();
#endif
                    return copied ? registry.SetReference(set_->Access(), made, to.skeleton,
                                                          from.skeleton.Handle())
                                  : Move(copied);
                });
        });
}

} // namespace rocks::clip_retarget
