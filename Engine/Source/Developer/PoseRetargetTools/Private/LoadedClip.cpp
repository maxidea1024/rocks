#include "LoadedClip.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "OpenedRetarget.h"
#include "TransientBulkSource.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Diagnostics/Log.h>
#include <PoseRetargetTools/ClipRetargetItem.h>

namespace rocks::clip_retarget {

namespace {

// 원본의 frame rate 그대로 재생 데이터를 만들고 원본 메시에 묶는다.
Result<void> BuildPlayback(const AnimationClip& clip, const Skeleton& skeleton,
                           const PoseSkeleton& bones, const ClipSource& source,
                           ClipRetargetItem& item, LoadedClip& out) noexcept {
    ClipBuildInput input;
    input.source = &source;
    input.curves = clip.source.curves.View();
    input.transformCurves = clip.source.transformCurves.View();
    input.attributes = clip.source.attributes.View();
    input.skeleton = &skeleton;
    input.targetRate = source.frameRate;
    ClipBuildReport report(out.playback.tracks.GetAllocator());
    ClipDiagnostic failure;
    if (auto built = BuildClipPlayback(input, out.playback, report, &failure); !built) {
        item.diagnostic = {.code = failure.code, .error = built.Error(), .asset = item.source};
        return built;
    }

    if (!report.warnings.IsEmpty()) {
        Log::Warning(LogClipRetarget,
                     "{}: {} tracks or attributes have no bone in the skeleton and are left out",
                     item.sourcePath.View(), report.warnings.Size());
    }

    out.droppedTransformCurves = report.skippedTransformCurves;
    ClipBindingReport bindingReport(out.playback.tracks.GetAllocator());
    auto bound = BuildClipBinding(bones, skeleton, out.playback, clip.retargetSource, out.binding,
                                  bindingReport);
    for (const ClipBindingWarning& warning : bindingReport.warnings) {
        Log::Warning(LogClipRetarget, "{}: {} (bone {})", item.sourcePath.View(),
                     ClipBindingWarningName(warning.kind), warning.index);
    }

    return bound;
}

} // namespace

Result<AssetId> ReadBaseClip(EditorPackageSet& set, ObjectHandle clip, bool& isMissing) noexcept {
    ObjectHandle base;
    bool isNeeded = false;
    auto step = ReadAsset<AnimationClip>(set, clip, [&](const AnimationClip& value) noexcept {
        base = AnimationClipBaseClip(value);
        isNeeded = value.additive.type != AdditiveType::None &&
                   (value.additive.basePose == AdditiveBasePose::Scaled ||
                    value.additive.basePose == AdditiveBasePose::Frame);
        return Result<void>::Success();
    });
    isMissing = isNeeded && base.IsNull();
    AssetId id;
    if (step && !base.IsNull()) {
        step = ReadAsset<AnimationClip>(set, base, [&](const AnimationClip& value) noexcept {
            id = value.Id();
            return Result<void>::Success();
        });
    }

    return step ? Result<AssetId>::Success(id) : Result<AssetId>::Failure(step.Error());
}

Result<void> LoadClip(EditorPackageSet& set, const OpenedRetarget& assets,
                      const PoseSkeleton& bones, const RetargetCurveOutput& curves,
                      ClipRetargetItem& item, LoadedClip& out) noexcept {
    auto opened = OpenAsset(set, item.source, GeneratedType<AnimationClip>::Id(), &item.diagnostic);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    bool isMissing = false;
    auto base = ReadBaseClip(set, opened.Value(), isMissing);
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    if (isMissing || !(base.Value() == item.baseClip)) {
        item.issue = ClipRetargetIssue::DependencyFailed;
        return Result<void>::Success();
    }

    return ReadAsset<AnimationClip>(
        set, opened.Value(), [&](const AnimationClip& clip) noexcept -> Result<void> {
            if (clip.skeleton.Handle() != assets.sourceSkeleton) {
                item.issue = ClipRetargetIssue::OtherSkeleton;
                return Result<void>::Success();
            }

            ClipSource source(out.playback.tracks.GetAllocator());
            ClipDiagnostic failure;
            TransientBulkSource bulk(*set.Find(item.source)->store,
                                     out.playback.tracks.GetAllocator());
            if (auto loaded =
                    LoadClipSource(clip.source, bulk, *set.Registry().Names(), source, &failure);
                !loaded) {
                item.diagnostic = {
                    .code = failure.code, .error = loaded.Error(), .asset = item.source};
                return loaded;
            }

            if (auto copied = out.fields.Copy(clip, curves); !copied) {
                return copied;
            }

            return ReadAsset<Skeleton>(
                set, assets.sourceSkeleton, [&](const Skeleton& skeleton) noexcept {
                    return BuildPlayback(clip, skeleton, bones, source, item, out);
                });
        });
}

} // namespace rocks::clip_retarget
