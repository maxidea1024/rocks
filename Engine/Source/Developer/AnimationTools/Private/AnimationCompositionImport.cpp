#include <AnimationTools/AnimationCompositionImport.h>
#include <AnimationTools/ChildAnimationComposition.h>

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationCompositionSubstitution.generated.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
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
// 이름이 잘못된 syncGroup과 syncSlot의 InvalidSetting detail이다.
constexpr uint64 SyncGroupPosition = 4;
constexpr uint64 SyncSlotPosition = 5;
// 파생 컴포지션의 TypeMismatch detail이다(대신 쓸 클립은 TargetPosition + 바꾸기 번호).
constexpr uint64 ParentPosition = 1;
constexpr uint64 TargetPosition = 2;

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
    Name syncGroup{};
    Name syncSlot{};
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

            auto clip =
                AddClip(context, item.clip, ClipPosition + position, out.clipIds, out.clips);
            if (!clip) {
                return Result<void>::Failure(clip.Error());
            }

            AnimationCompositionSegment segment;
            segment.clip = clip.Value();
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
#if ROCKS_WITH_EDITOR_DATA
        auto slot = InternChecked(context, names, source.linkSlot, index);
        if (!slot) {
            return Result<void>::Failure(slot.Error());
        }

        section.linkMethod = source.linkMethod;
        section.linkSlot = slot.Value();
#endif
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

    auto syncGroup = InternOptional(context, names, spec.syncGroup, SyncGroupPosition);
    if (!syncGroup) {
        return Result<void>::Failure(syncGroup.Error());
    }

    auto syncSlot = InternOptional(context, names, spec.syncSlot, SyncSlotPosition);
    if (!syncSlot) {
        return Result<void>::Failure(syncSlot.Error());
    }

    out.syncGroup = syncGroup.Value();
    out.syncSlot = syncSlot.Value();
    out.timeStretchCurve = stretch.Value();
    out.blendInProfile = profileIn.Value();
    out.blendOutProfile = profileOut.Value();
    out.blendInCurve = blendIn.Value();
    out.blendOutCurve = blendOut.Value();
    return Result<void>::Success();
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

#if ROCKS_WITH_EDITOR_DATA
    // 전에는 파생이었을 수 있다.
    if (auto set = registry.SetReference(access, output, composition.parent, ObjectHandle{});
        !set) {
        return set;
    }

    if (auto cleared = registry.ClearElements(access, output, composition.substitutions);
        !cleared) {
        return cleared;
    }
#endif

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
    composition.syncGroup = values.syncGroup;
    composition.syncSlot = values.syncSlot;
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
    const ObjectAccessContext& access = context.Access();
    Array<AnimationCompositionDiagnostic> issues(registry.ObjectAllocator());
    AnimationCompositionDiagnostic found;
    const auto valid = ReadMergedAnimationComposition(
        registry, access, output,
        AnimationCompositionReader::CreateLambda([&](const AnimationComposition& merged) noexcept {
            return ValidateAnimationComposition(registry, access, merged, &found);
        }),
        &issues);
    if (valid && issues.IsEmpty()) {
        return Result<void>::Success();
    }

    // 부모와 합치면서 찾은 문제가 먼저다. 합친 내용의 위반은 거기서 비롯됐을 수 있다.
    if (!issues.IsEmpty() && (valid || valid.Error() != ErrorCode::OutOfMemory)) {
        found = issues[0];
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

#if ROCKS_WITH_EDITOR_DATA
// 출력이 지금 파생 컴포지션인지 본다.
Result<bool> IsChild(AssetImportContext& context, ObjectHandle output) noexcept {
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

    return Result<bool>::Success(IsChildAnimationComposition(*value.Value()));
}

// 부모와 바꿀 클립을 출력에 쓴다. targets는 바꾸기마다의 클립이다.
Result<void> WriteLink(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle output, const AnimationCompositionImportSpec& spec,
                       ObjectHandle skeleton, ObjectHandle parent,
                       Span<const ObjectHandle> targets) noexcept {
    auto borrowed = registry.ResolveForWrite<AnimationComposition>(access, output);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    AnimationComposition& composition = *value.Value();
    auto& items = composition.substitutions;
    auto done = registry.SetReference(access, output, composition.skeleton, skeleton);
    done = done ? registry.SetReference(access, output, composition.parent, parent) : Move(done);
    done = done ? registry.ClearElements(access, output, items) : Move(done);
    for (usize index = 0; done && index < targets.Size(); ++index) {
        const auto added = registry.AddElement(access, output, items);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        AnimationCompositionSubstitution& item = items[added.Value()];
        done = item.source.TryAssign(spec.substitutions[index].source, StringView());
        done = done ? registry.SetElementReference(access, output, items, added.Value(),
                                                   item.target, targets[index])
                    : Move(done);
    }

    return done;
}
#endif

// 파생 컴포지션을 만든다. 부모에서 오는 필드는 모두 비운다.
Result<void> ImportChild(AssetImportContext& context, ObjectHandle output,
                         const AnimationCompositionImportSpec& spec,
                         AnimationCompositionDiagnostic* issue) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    auto skeleton = OpenTyped(context, spec.skeleton, TypeIdOf<Skeleton>(), SkeletonPosition);
    if (!skeleton) {
        return Result<void>::Failure(skeleton.Error());
    }

    auto parent = OpenTyped(context, spec.parent, TypeIdOf<AnimationComposition>(), ParentPosition);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    if (parent.Value() == output) {
        return Invalid(context, 0);
    }

    Array<ObjectHandle> targets(registry.ObjectAllocator());
    for (usize index = 0; index < spec.substitutions.Size(); ++index) {
        const CompositionImportSubstitution& item = spec.substitutions[index];
        if (item.source.IsNull() || item.target.IsNull()) {
            return Invalid(context, index);
        }

        auto target =
            OpenTyped(context, item.target, TypeIdOf<AnimationClip>(), TargetPosition + index);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        if (!targets.TryPushBack(target.Value())) {
            return OutOfMemory(context);
        }
    }

    auto written =
        WriteLink(registry, access, output, spec, skeleton.Value(), parent.Value(), targets.View());
    written = written ? ClearMergedAnimationComposition(registry, access, output) : Move(written);
    return written ? WarnIssue(context, output, issue)
                   : context.Fail(AssetDiagnosticCode::None, written.Error(), 0);
#else
    (void)output;
    (void)spec;
    (void)issue;
    return context.Fail(AssetDiagnosticCode::None, ErrorCode::Unsupported, 0);
#endif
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

    const bool isChild = !spec.parent.IsNull();
    if (spec.skeleton.IsNull() ||
        (!isChild && (spec.tracks.IsEmpty() || spec.sections.IsEmpty()))) {
        return Invalid(context, 0);
    }

    if (isChild) {
        return ImportChild(context, output, spec, issue);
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

    auto keep =
        KeepsSettings<AnimationComposition>(context, output, spec.replaceSettingsOnReimport);
    if (!keep) {
        return Result<void>::Failure(keep.Error());
    }

    bool keepsSettings = keep.Value();
#if ROCKS_WITH_EDITOR_DATA
    // 파생이던 출력의 이벤트와 재생 설정은 비어 있다. 지킬 것이 없다.
    if (keepsSettings) {
        const auto wasChild = IsChild(context, output);
        if (!wasChild) {
            return Result<void>::Failure(wasChild.Error());
        }

        keepsSettings = !wasChild.Value();
    }
#endif

    if (!keepsSettings) {
        if (auto built = BuildSettings(context, *names, spec, values); !built) {
            return built;
        }
    }

    // 2. 출력.
    if (auto written = WriteComposition(registry, access, output, spec, keepsSettings, values);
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
