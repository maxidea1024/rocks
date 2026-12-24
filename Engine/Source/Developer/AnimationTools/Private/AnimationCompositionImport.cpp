#include <AnimationTools/AnimationCompositionImport.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Core/Diagnostics/Log.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>

#include "AnimationImportCommon.h"

// 애니메이션 컴포지션 임포트 서비스다(Docs/Design/UnrealExchange 21.5절).
namespace rocks {

namespace animation_composition_import {

using namespace animation_import;

inline constexpr LogCategory LogCompositionImport{"AnimationCompositionImport"};

// 참조의 TypeMismatch detail이다(클립은 ClipPosition + 세그먼트 번호).
constexpr uint64 SkeletonPosition = 0;
constexpr uint64 BlendInCurvePosition = 1;
constexpr uint64 BlendOutCurvePosition = 2;
constexpr uint64 ClipPosition = 3;
// 이름이 잘못된 timeStretchCurve의 InvalidSetting detail이다.
constexpr uint64 TimeStretchCurvePosition = 3;

// 명세에서 만든 값이다(출력에 쓰기 전).
struct CompositionValues {
    explicit CompositionValues(Allocator& allocator) noexcept
        : clipIds(allocator), clips(allocator), tracks(allocator), sections(allocator),
          curves(allocator), events(allocator), eventTracks(allocator) {
    }

    // 서로 다른 클립의 id와 그 객체다(처음 나온 순서 — 두 배열의 번호가 같다).
    Array<AssetId> clipIds;
    Array<ObjectHandle> clips;
    Array<AnimationCompositionSlotTrack> tracks;
    Array<AnimationCompositionSection> sections;
    Array<ClipCurve> curves;
    Array<ClipEvent> events;
    Array<Name> eventTracks;
    ObjectHandle skeleton{};
    ObjectHandle blendInCurve{};
    ObjectHandle blendOutCurve{};
    Name blendInProfile{};
    Name blendOutProfile{};
    Name timeStretchCurve{};
    uint64 droppedProperties = 0;
};

// 슬롯 트랙과 세그먼트를 만들고, 처음 나온 클립을 열어 목록에 더한다.
Result<void> BuildTracks(AssetImportContext& context, NamePool& names,
                         const AnimationCompositionImportSpec& spec,
                         CompositionValues& out) noexcept {
    uint64 position = 0;
    for (usize index = 0; index < spec.tracks.Size(); ++index) {
        const CompositionImportTrack& source = spec.tracks[index];
        auto slot = InternChecked(context, names, source.slot, index);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        AnimationCompositionSlotTrack track(out.tracks.GetAllocator());
        track.slot = slot.Value();
        if (!track.segments.TryReserve(source.segments.Size())) {
            return OutOfMemory(context);
        }

        for (const CompositionImportSegment& item : source.segments) {
            if (item.clip.IsNull()) {
                return Invalid(context, position);
            }

            uint32 clip = 0;
            while (clip < out.clipIds.Size() && out.clipIds[clip] != item.clip) {
                ++clip;
            }

            if (clip == out.clipIds.Size()) {
                auto opened = OpenTyped(context, item.clip, TypeIdOf<AnimationClip>(),
                                        ClipPosition + position);
                if (!opened) {
                    return Result<void>::Failure(opened.Error());
                }

                if (!out.clipIds.TryPushBack(item.clip) || !out.clips.TryPushBack(opened.Value())) {
                    return OutOfMemory(context);
                }
            }

            AnimationCompositionSegment segment;
            segment.clip = clip;
            segment.clipStartTime = item.clipStartTime;
            segment.clipEndTime = item.clipEndTime;
            segment.playRate = item.playRate;
            segment.loopCount = item.loopCount;
            // 자리를 이미 잡아 실패하지 않는다.
            (void)track.segments.TryPushBack(segment);
            ++position;
        }

        if (!out.tracks.TryPushBack(Move(track))) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

// 섹션을 시작 시간 순으로 만든다(시간이 같으면 명세 순서 — 검증이 알린다).
Result<void> BuildSections(AssetImportContext& context, NamePool& names,
                           Span<const CompositionImportSection> sections,
                           Array<AnimationCompositionSection>& out) noexcept {
    for (usize index = 0; index < sections.Size(); ++index) {
        const CompositionImportSection& source = sections[index];
        auto name = InternChecked(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto next = InternChecked(context, names, source.nextSection, index);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        AnimationCompositionSection section;
        section.name = name.Value();
        section.startTime = source.startTime;
        section.nextSection = next.Value();
        if (!out.TryPushBack(section)) {
            return OutOfMemory(context);
        }

        for (usize at = out.Size() - 1; at > 0 && section.startTime < out[at - 1].startTime; --at) {
            out[at] = out[at - 1];
            out[at - 1] = section;
        }
    }

    return Result<void>::Success();
}

// 빈 이름은 None이다.
Result<Name> InternOptional(AssetImportContext& context, NamePool& names, StringView text,
                            uint64 position) noexcept {
    return text.IsEmpty() ? Result<Name>::Success(Name{})
                          : InternChecked(context, names, text, position);
}

// 이벤트·이벤트 트랙과 블렌드의 커브 참조·프로필 이름을 만든다(보존하는 재임포트는 부르지 않는다).
Result<void> BuildSettings(AssetImportContext& context, NamePool& names,
                           const AnimationCompositionImportSpec& spec,
                           CompositionValues& out) noexcept {
    if (auto built = AppendEvents(context, names, spec.events, out.events, out.droppedProperties);
        !built) {
        return built;
    }

    SortClipEvents(out.events);
    if (auto built = AppendNames(context, names, spec.eventTracks, out.eventTracks); !built) {
        return built;
    }

    auto blendIn = OpenTyped(context, spec.blendIn.customCurve, TypeIdOf<FloatCurveAsset>(),
                             BlendInCurvePosition);
    if (!blendIn) {
        return Result<void>::Failure(blendIn.Error());
    }

    auto blendOut = OpenTyped(context, spec.blendOut.customCurve, TypeIdOf<FloatCurveAsset>(),
                              BlendOutCurvePosition);
    if (!blendOut) {
        return Result<void>::Failure(blendOut.Error());
    }

    auto profileIn = InternOptional(context, names, spec.blendIn.boneProfile, BlendInCurvePosition);
    if (!profileIn) {
        return Result<void>::Failure(profileIn.Error());
    }

    auto profileOut =
        InternOptional(context, names, spec.blendOut.boneProfile, BlendOutCurvePosition);
    if (!profileOut) {
        return Result<void>::Failure(profileOut.Error());
    }

    auto stretch = InternOptional(context, names, spec.timeStretchCurve, TimeStretchCurvePosition);
    if (!stretch) {
        return Result<void>::Failure(stretch.Error());
    }

    out.timeStretchCurve = stretch.Value();
    out.blendInProfile = profileIn.Value();
    out.blendOutProfile = profileOut.Value();
    out.blendInCurve = blendIn.Value();
    out.blendOutCurve = blendOut.Value();
    return Result<void>::Success();
}

// 이벤트와 재생 설정을 지켜야 하는 재임포트인지 본다. 스켈레톤이 빈 출력은 아직 채운 적이 없으므로
// 첫 임포트로 본다(클립 임포트와 같은 규칙).
Result<bool> KeepsSettings(AssetImportContext& context, ObjectHandle output,
                           const AnimationCompositionImportSpec& spec) noexcept {
    if (!context.IsExistingOutput(output) || spec.replaceSettingsOnReimport) {
        return Result<bool>::Success(false);
    }

    auto borrowed = context.Registry().Resolve<AnimationComposition>(context.Access(), output);
    if (!borrowed) {
        (void)context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
        return Result<bool>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        (void)context.Fail(AssetDiagnosticCode::None, value.Error(), 0);
        return Result<bool>::Failure(value.Error());
    }

    return Result<bool>::Success(!value.Value()->skeleton.Handle().IsNull());
}

Result<void> WriteBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle output, const CompositionImportBlend& source,
                        ObjectHandle curve, Name profile, AnimationCompositionBlend& out) noexcept {
    out.time = source.time;
    out.easing = source.easing;
    out.mode = source.mode;
    out.boneProfile = profile;
    return registry.SetReference(access, output, out.customCurve, curve);
}

// 만든 값을 출력에 쓴다.
Result<void> WriteComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle output, const AnimationCompositionImportSpec& spec,
                              bool keepSettings, CompositionValues& values) noexcept {
    auto borrowed = registry.ResolveForWrite<AnimationComposition>(access, output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationComposition& composition = *value.Value();
    if (auto set = registry.SetReference(access, output, composition.skeleton, values.skeleton);
        !set) {
        return set;
    }

    if (auto set =
            registry.AssignReferences(access, output, composition.clips, values.clips.View());
        !set) {
        return set;
    }

    composition.slotTracks = Move(values.tracks);
    composition.sections = Move(values.sections);
    composition.curves = Move(values.curves);
    if (keepSettings) {
        return Result<void>::Success();
    }

    composition.events = Move(values.events);
    composition.eventTracks = Move(values.eventTracks);
    composition.blendOutTriggerTime = spec.blendOutTriggerTime;
    composition.autoBlendOut = spec.autoBlendOut;
    composition.rateScale = spec.rateScale;
    composition.timeStretchCurve = values.timeStretchCurve;
    if (auto written = WriteBlend(registry, access, output, spec.blendIn, values.blendInCurve,
                                  values.blendInProfile, composition.blendIn);
        !written) {
        return written;
    }

    return WriteBlend(registry, access, output, spec.blendOut, values.blendOutCurve,
                      values.blendOutProfile, composition.blendOut);
}

// 채운 컴포지션을 검증한다. 위반은 경고이고, 할당 실패처럼 진단 코드가 없는 오류만 실패다.
Result<void> WarnIssue(AssetImportContext& context, ObjectHandle output,
                       AnimationCompositionDiagnostic* issue) noexcept {
    ObjectRegistry& registry = context.Registry();
    auto borrowed = registry.Resolve<AnimationComposition>(context.Access(), output);
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error(), 0);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return context.Fail(AssetDiagnosticCode::None, value.Error(), 0);
    }

    AnimationCompositionDiagnostic found;
    auto valid = ValidateAnimationComposition(registry, context.Access(), *value.Value(), &found);
    if (valid) {
        return Result<void>::Success();
    }

    if (found.code == AssetDiagnosticCode::None) {
        return context.Fail(AssetDiagnosticCode::None, valid.Error(), 0);
    }

    if (issue != nullptr) {
        *issue = found;
    }

    const uint64 detail = found.index == AnimationCompositionNoIndex ? 0 : found.index;
    Log::Warning(
        LogCompositionImport,
        "The imported animation composition breaks the {Issue} rule at index {Index}, item "
        "{Related} (clip rule {ClipIssue}); cooking and playback reject it until it is "
        "fixed",
        AnimationCompositionIssueName(found.issue), detail,
        found.related == AnimationCompositionNoIndex ? 0 : found.related,
        ClipIssueName(found.clipIssue));
    return context.Warn(AssetDiagnosticCode::AnimationCompositionNotPlayable, detail);
}

} // namespace animation_composition_import

Result<void> ImportAnimationComposition(AssetImportContext& context, ObjectHandle output,
                                        const AnimationCompositionImportSpec& spec,
                                        AnimationCompositionDiagnostic* issue) noexcept {
    using namespace animation_composition_import;
    if (issue != nullptr) {
        *issue = AnimationCompositionDiagnostic{};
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

    if (outputType.Value().Id() != TypeIdOf<AnimationComposition>()) {
        return context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch, 0);
    }

    if (spec.skeleton.IsNull() || spec.tracks.IsEmpty() || spec.sections.IsEmpty()) {
        return Invalid(context, 0);
    }

    // 1. 명세 값과 참조를 모두 만든 뒤에 출력을 바꾼다.
    CompositionValues values(registry.ObjectAllocator());
    auto skeleton = OpenTyped(context, spec.skeleton, TypeIdOf<Skeleton>(), SkeletonPosition);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    values.skeleton = skeleton.Value();
    if (auto built = BuildTracks(context, *names, spec, values); !built) {
        return built;
    }

    if (auto built = BuildSections(context, *names, spec.sections, values.sections); !built) {
        return built;
    }

    if (auto built = AppendCurves(context, *names, spec.curves, values.curves); !built) {
        return built;
    }

    auto keep = KeepsSettings(context, output, spec);
    if (!keep) {
        return Result<void>::Failure(keep.Error());
    }

    if (!keep.Value()) {
        if (auto built = BuildSettings(context, *names, spec, values); !built) {
            return built;
        }
    }

    // 2. 출력.
    if (auto written = WriteComposition(registry, access, output, spec, keep.Value(), values);
        !written) {
        return context.Fail(AssetDiagnosticCode::None, written.Error(), 0);
    }

    // 3. 경고.
    if (values.droppedProperties != 0) {
        if (auto warned =
                context.Warn(AssetDiagnosticCode::EventPropertiesDropped, values.droppedProperties);
            !warned) {
            return warned;
        }
    }

    return WarnIssue(context, output, issue);
}

} // namespace rocks
