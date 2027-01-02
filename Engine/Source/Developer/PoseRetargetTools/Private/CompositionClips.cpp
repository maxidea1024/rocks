#include "CompositionClips.h"

#include "AssetAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/ChildAnimationComposition.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

namespace rocks::clip_retarget {

namespace {

Result<void> AddClip(EditorPackageSet& set, ObjectHandle clip, CompositionClips& out) noexcept {
    AssetId id;
    auto read = ReadAsset<AnimationClip>(set, clip, [&](const AnimationClip& value) noexcept {
        id = value.Id();
        return Result<void>::Success();
    });
    if (!read) {
        return read;
    }

    for (const AssetId known : out.ids) {
        if (known == id) {
            return Result<void>::Success();
        }
    }

    return out.ids.TryPushBack(id);
}

} // namespace

Result<void> ReadCompositionClips(EditorPackageSet& set, ObjectHandle composition,
                                  CompositionClips& out) noexcept {
    auto looked = ReadAsset<AnimationComposition>(
        set, composition, [&out](const AnimationComposition& value) noexcept {
            out.isChild = IsChildAnimationComposition(value);
            return Result<void>::Success();
        });
    if (!looked) {
        return looked;
    }

    const auto read = [&set, &out](const AnimationComposition& value) noexcept -> Result<void> {
        out.skeleton = value.skeleton.Handle();
        for (usize index = 0; index < value.clips.Size(); ++index) {
            const ObjectHandle clip = value.clips[index];
            if (clip.IsNull()) {
                out.isMissing = true;
                continue;
            }

            if (auto added = AddClip(set, clip, out); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    Array<AnimationCompositionDiagnostic> issues(out.ids.GetAllocator());
    auto done =
        ReadMergedAnimationComposition(set.Registry(), set.Access(), composition,
                                       AnimationCompositionReader::CreateLambda(read), &issues);
    out.isMissing = out.isMissing || !issues.IsEmpty();
    return done;
}

ClipRetargetIssue FindCopyIssue(const EditorPackageSet& set, AssetId source,
                                AssetDiagnostic& diagnostic) noexcept {
    // 새 엔진이 저장한 것이라 모르는 값이 사라진다.
    const EditorPackageInfo& info = *set.Find(source);
    if (info.readOnly) {
        diagnostic = {.code = AssetDiagnosticCode::NewerVersion,
                      .error = ErrorCode::Unsupported,
                      .asset = source};
        return ClipRetargetIssue::Unreadable;
    }

    if (const PackageUnresolvedImport* lost = set.FirstUnresolved(info); lost != nullptr) {
        diagnostic = {.code = AssetDiagnosticCode::MissingDependency,
                      .error = ErrorCode::InvalidArgument,
                      .asset = source,
                      .related = lost->target};
        return ClipRetargetIssue::DependencyFailed;
    }

    return ClipRetargetIssue::None;
}

} // namespace rocks::clip_retarget
