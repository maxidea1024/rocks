#include <AnimationTools/AnimationBlendImport.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>

#include "AnimationImportCommon.h"

// 애니메이션 블렌드 임포트 서비스다(Docs/Design/UnrealExchange 23.5절).
namespace rocks {

namespace animation_blend_import {

using namespace animation_import;

inline constexpr LogCategory LogBlendImport{"AnimationBlendImport"};

// 참조의 TypeMismatch detail이다(클립은 ClipPosition + 표본 번호).
constexpr uint64 SkeletonPosition = 0;
constexpr uint64 ClipPosition = 1;

// 명세에서 만든 값이다(출력에 쓰기 전).
struct BlendValues {
    explicit BlendValues(Allocator& allocator) noexcept
        : clipIds(allocator), clips(allocator), axes(allocator), samples(allocator),
          boneSpeeds(allocator)
#if ROCKS_WITH_EDITOR_DATA
          ,
          analysis(allocator)
#endif
    {
    }

    // 서로 다른 클립의 id와 그 객체다(처음 나온 순서 — 두 배열의 번호가 같다).
    Array<AssetId> clipIds;
    Array<ObjectHandle> clips;
    Array<AnimationBlendAxis> axes;
    Array<AnimationBlendSample> samples;
    Array<AnimationBlendBoneSpeed> boneSpeeds;
    ObjectHandle skeleton{};
    Name boneProfile{};
#if ROCKS_WITH_EDITOR_DATA
    Array<AnimationBlendAnalysis> analysis;
#endif
};

Result<void> BuildAxes(AssetImportContext& context, NamePool& names,
                       Span<const BlendImportAxis> axes, Array<AnimationBlendAxis>& out) noexcept {
    for (usize index = 0; index < axes.Size(); ++index) {
        const BlendImportAxis& source = axes[index];
        auto name = InternChecked(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        AnimationBlendAxis axis;
        axis.name = name.Value();
        axis.min = source.min;
        axis.max = source.max;
        axis.gridDivisions = source.gridDivisions;
#if ROCKS_WITH_EDITOR_DATA
        axis.snapToGrid = source.snapToGrid;
#endif
        axis.wrapInput = source.wrapInput;
        axis.smoothing = source.smoothing;
        axis.smoothingTime = source.smoothingTime;
        axis.dampingRatio = source.dampingRatio;
        axis.maxSpeed = source.maxSpeed;
        if (!out.TryPushBack(axis)) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

// 표본을 만들고, 처음 나온 클립을 열어 목록에 더한다.
Result<void> BuildSamples(AssetImportContext& context, Span<const BlendImportSample> samples,
                          BlendValues& out) noexcept {
    for (usize index = 0; index < samples.Size(); ++index) {
        const BlendImportSample& source = samples[index];
        if (source.clip.IsNull()) {
            return Invalid(context, index);
        }

        auto clip = AddClip(context, source.clip, ClipPosition + index, out.clipIds, out.clips);
        if (!clip) {
            return Result<void>::Failure(clip.Error());
        }

        AnimationBlendSample sample;
        sample.clip = clip.Value();
        sample.position = source.position;
        sample.rateScale = source.rateScale;
        sample.useSingleFrame = source.singleFrameTime.HasValue();
        sample.singleFrameTime = source.singleFrameTime.ValueOr(0.0f);
#if ROCKS_WITH_EDITOR_DATA
        sample.includeInAnalyzeAll = source.includeInAnalyzeAll;
#endif
        if (!out.samples.TryPushBack(sample)) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
// 축의 분석 설정을 만든다(보존하는 재임포트는 부르지 않는다).
Result<void> BuildAnalysis(AssetImportContext& context, NamePool& names,
                           Span<const BlendImportAnalysis> sources,
                           Array<AnimationBlendAnalysis>& out) noexcept {
    for (usize index = 0; index < sources.Size(); ++index) {
        const BlendImportAnalysis& source = sources[index];
        AnimationBlendAnalysis analysis;
        const struct {
            StringView text;
            Name& name;
        } texts[] = {{source.bone, analysis.bone},
                     {source.socket, analysis.socket},
                     {source.spaceBone, analysis.spaceBone},
                     {source.spaceSocket, analysis.spaceSocket}};
        for (const auto& item : texts) {
            auto name = InternChecked(context, names, item.text, index);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            item.name = name.Value();
        }

        analysis.function = source.function;
        analysis.axis = source.axis;
        analysis.angle = source.angle;
        analysis.space = source.space;
        analysis.startFraction = source.startFraction;
        analysis.endFraction = source.endFraction;
        analysis.boneForward = source.boneForward;
        analysis.boneRight = source.boneRight;
        analysis.characterForward = source.characterForward;
        analysis.characterUp = source.characterUp;
        analysis.yawFrom = source.yawFrom;
        if (!out.TryPushBack(analysis)) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}
#endif

// 본별 속도와 프로필 이름을 만든다(보존하는 재임포트는 부르지 않는다).
Result<void> BuildSettings(AssetImportContext& context, NamePool& names,
                           const AnimationBlendImportSpec& spec, BlendValues& out) noexcept {
    for (usize index = 0; index < spec.boneWeightSpeeds.Size(); ++index) {
        auto bone = InternChecked(context, names, spec.boneWeightSpeeds[index].bone, index);
        if (!bone) {
            return Result<void>::Failure(bone.Error());
        }

        if (!out.boneSpeeds.TryPushBack(
                AnimationBlendBoneSpeed{bone.Value(), spec.boneWeightSpeeds[index].speed})) {
            return OutOfMemory(context);
        }
    }

    auto profile = InternChecked(context, names, spec.boneProfile, 0);
    if (!profile) {
        return Result<void>::Failure(profile.Error());
    }

    out.boneProfile = profile.Value();
    return Result<void>::Success();
}

// 축 수가 그대로면 blend의 완화 설정을 새 축으로 옮긴다.
void KeepSmoothing(const AnimationBlend& blend, Array<AnimationBlendAxis>& axes) noexcept {
    if (blend.axes.Size() != axes.Size()) {
        return;
    }

    for (usize index = 0; index < axes.Size(); ++index) {
        const AnimationBlendAxis& kept = blend.axes[index];
        axes[index].smoothing = kept.smoothing;
        axes[index].smoothingTime = kept.smoothingTime;
        axes[index].dampingRatio = kept.dampingRatio;
        axes[index].maxSpeed = kept.maxSpeed;
    }
}

// 보존한 rateAxis를 새 축에서도 쓸 수 있는지다. 없어진 축과 감싸는 축은 쓸 수 없다.
bool CanKeepRateAxis(const AnimationBlend& blend) noexcept {
    if (blend.rateAxis == AnimationBlendRateAxis::None) {
        return true;
    }

    const usize index = blend.rateAxis == AnimationBlendRateAxis::First ? 0 : 1;
    return index < blend.axes.Size() && !blend.axes[index].wrapInput;
}

// 만든 값을 출력에 쓴다.
Result<void> WriteBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle output, const AnimationBlendImportSpec& spec,
                        bool keepSettings, BlendValues& values) noexcept {
    auto borrowed = registry.ResolveForWrite<AnimationBlend>(access, output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationBlend& blend = *value.Value();
    if (auto set = registry.SetReference(access, output, blend.skeleton, values.skeleton); !set) {
        return set;
    }

    if (auto set = registry.AssignReferences(access, output, blend.clips, values.clips.View());
        !set) {
        return set;
    }

    if (keepSettings) {
        KeepSmoothing(blend, values.axes);
    }

    blend.axes = Move(values.axes);
    blend.samples = Move(values.samples);
    if (keepSettings) {
        if (!CanKeepRateAxis(blend)) {
            blend.rateAxis = AnimationBlendRateAxis::None;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (blend.analysis.Size() > blend.axes.Size()) {
            // 줄이는 것은 실패하지 않는다.
            (void)blend.analysis.TryRemoveAt(blend.axes.Size(),
                                             blend.analysis.Size() - blend.axes.Size());
        }
#endif

        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto set = blend.previewMesh.TryAssign(spec.previewMesh, StringView()); !set) {
        return set;
    }

    if (auto set = blend.previewBaseClip.TryAssign(spec.previewBaseClip, StringView()); !set) {
        return set;
    }

    blend.analysis = Move(values.analysis);
#endif

    blend.useGrid = spec.useGrid;
    blend.diagonal = spec.diagonal;
    blend.rateAxis = spec.rateAxis;
    blend.weightSpeed = spec.weightSpeed;
    blend.weightEaseInOut = spec.weightEaseInOut;
    blend.boneWeightSpeeds = Move(values.boneSpeeds);
    blend.boneProfile = values.boneProfile;
    blend.boneProfileSpeed = spec.boneProfileSpeed;
    blend.meshSpaceBoneBlend = spec.meshSpaceBoneBlend;
    blend.loop = spec.loop;
    blend.markerSync = spec.markerSync;
    blend.matchMarkerPhases = spec.matchMarkerPhases;
    blend.eventMode = spec.eventMode;
    return Result<void>::Success();
}

// 채운 블렌드를 검증한다. 위반은 경고이고, 할당 실패처럼 진단 코드가 없는 오류만 실패다.
Result<void> WarnIssue(AssetImportContext& context, ObjectHandle output,
                       AnimationBlendDiagnostic* issue) noexcept {
    ObjectRegistry& registry = context.Registry();
    auto borrowed = registry.Resolve<AnimationBlend>(context.Access(), output);
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return context.Fail(AssetDiagnosticCode::None, value.Error(), 0);
    }

    AnimationBlendDiagnostic found;
    auto valid = ValidateAnimationBlend(registry, context.Access(), *value.Value(), &found);
    if (valid) {
        return Result<void>::Success();
    }

    if (found.code == AssetDiagnosticCode::None) {
        return context.Fail(AssetDiagnosticCode::None, valid.Error(), 0);
    }

    if (issue != nullptr) {
        *issue = found;
    }

    const uint64 detail = found.index == AnimationBlendNoIndex ? 0 : found.index;
    Log::Warning(LogBlendImport,
                 "The imported animation blend breaks the {Issue} rule at index {Index}, item "
                 "{Related}; cooking and playback reject it until it is fixed",
                 AnimationBlendIssueName(found.issue), detail,
                 found.related == AnimationBlendNoIndex ? 0 : found.related);
    return context.Warn(AssetDiagnosticCode::AnimationBlendNotPlayable, detail);
}

} // namespace animation_blend_import

Result<void> ImportAnimationBlend(AssetImportContext& context, ObjectHandle output,
                                  const AnimationBlendImportSpec& spec,
                                  AnimationBlendDiagnostic* issue) noexcept {
    using namespace animation_blend_import;
    if (issue != nullptr) {
        *issue = AnimationBlendDiagnostic{};
    }

    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, 0);
    }

    auto outputType = registry.AcquireType(access, output);
    if (!outputType) {
        return context.Fail(AssetDiagnosticCode::None, outputType.Error(), 0);
    }

    if (outputType.Value().Id() != TypeIdOf<AnimationBlend>()) {
        return context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, 0);
    }

    if (spec.skeleton.IsNull() || spec.axes.IsEmpty() || spec.axes.Size() > AnimationBlendMaxAxes ||
        spec.analysis.Size() > spec.axes.Size()) {
        return Invalid(context, 0);
    }

    // 1. 명세 값과 참조를 모두 만든 뒤에 출력을 바꾼다.
    BlendValues values(registry.ObjectAllocator());
    auto skeleton = OpenTyped(context, spec.skeleton, TypeIdOf<Skeleton>(), SkeletonPosition);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    values.skeleton = skeleton.Value();
    if (auto built = BuildAxes(context, *names, spec.axes, values.axes); !built) {
        return built;
    }

    if (auto built = BuildSamples(context, spec.samples, values); !built) {
        return built;
    }

    auto keep = KeepsSettings<AnimationBlend>(context, output, spec.replaceSettingsOnReimport);
    if (!keep) {
        return Result<void>::Failure(keep.Error());
    }

    if (!keep.Value()) {
        if (auto built = BuildSettings(context, *names, spec, values); !built) {
            return built;
        }

#if ROCKS_WITH_EDITOR_DATA
        if (auto built = BuildAnalysis(context, *names, spec.analysis, values.analysis); !built) {
            return built;
        }
#endif
    }

    // 2. 출력.
    if (auto written = WriteBlend(registry, access, output, spec, keep.Value(), values); !written) {
        return context.Fail(AssetDiagnosticCode::None, written.Error(), 0);
    }

    // 3. 경고.
    return WarnIssue(context, output, issue);
}

} // namespace rocks
