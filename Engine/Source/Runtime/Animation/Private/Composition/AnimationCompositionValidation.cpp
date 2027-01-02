#include "../AnimationInternal.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Animation/Skeleton.generated.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>
#include <Platform/PlatformMath.h>

// 애니메이션 컴포지션 검증이다(Docs/Design/AnimationComposition 4.3절).
namespace rocks {
namespace animation_composition_validation {

using Issue = AnimationCompositionIssue;
using Issues = animation_detail::IssueSink<AnimationCompositionDiagnostic>;

// 길이를 알 수 없을 때 쓴다. "길이 안"인지는 보지 않고 유한한지만 보게 된다.
constexpr double UnknownLength = platform::PlatformMath::Infinity<double>();

// 클립에서 읽은 값과 세그먼트가 썼는지다.
struct ClipFacts {
    double length = 0.0;
    float rateScale = 1.0f;
    AdditiveType additive = AdditiveType::None;
    // 값을 읽었는지다. 거짓이면 위의 값에 뜻이 없다.
    bool isKnown = false;
    // 같은 클립이 처음 나온 번호다. 앞에 없으면 자기 번호다. isUsed는 처음 것에만 둔다.
    uint32 first = 0;
    bool isUsed = false;
};

// 규칙 위반이다.
void Invalid(Issues& issues, Issue issue, uint32 index = AnimationCompositionNoIndex,
             uint32 related = AnimationCompositionNoIndex) noexcept {
    issues.Add(AnimationCompositionDiagnostic{AssetDiagnosticCode::InvalidAnimationComposition,
                                              ErrorCode::InvalidArgument, issue, ClipIssue::None,
                                              index, related});
}

// 비었거나 풀리지 않는 참조다.
void Missing(Issues& issues, ErrorCode error, Issue issue, uint32 index) noexcept {
    issues.Add(AnimationCompositionDiagnostic{AssetDiagnosticCode::MissingDependency, error, issue,
                                              ClipIssue::None, index, AnimationCompositionNoIndex});
}

// handle이 가리키는 에셋이다. 비었거나 풀리지 않으면 issue를 더하고 null이다. 포인터는 borrow가
// 살아 있는 동안만 쓴다.
template <class T>
const T* FindAsset(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle handle,
                   Issue issue, uint32 index, Borrow<T>& borrow, Issues& issues) noexcept {
    auto found = animation_detail::ResolveAsset(registry, access, handle, borrow);
    if (!found) {
        Missing(issues, found.Error(), issue, index);
        return nullptr;
    }

    return found.Value();
}

// 클립과 그 기준 클립이 컴포지션과 같은 스켈레톤을 쓰는지 본다. index는 클립 번호다.
void CheckClipSkeleton(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle skeleton, const AnimationClip& clip, uint32 index,
                       Issues& issues) noexcept {
    if (clip.skeleton.Handle() != skeleton) {
        Invalid(issues, Issue::ClipSkeleton, index);
        return;
    }

    auto matched = animation_detail::HasMatchingBaseClip(registry, access, clip, skeleton);
    if (!matched) {
        Missing(issues, matched.Error(), Issue::BaseClip, index);
    } else if (!matched.Value()) {
        Invalid(issues, Issue::BaseClip, index);
    }
}

// facts에 clips와 같은 수의 항목을 넣는다. 할당하지 못하면 issues.Fail을 부르고 false다.
bool CollectClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                  const AnimationComposition& composition, bool hasSkeleton,
                  Array<ClipFacts>& facts, Issues& issues) noexcept {
    const Span<const ObjectHandle> clips = composition.clips.View();
    if (auto sized = facts.TryResize(clips.Size()); !sized) {
        issues.Fail(sized.Error());
        return false;
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        ClipFacts& fact = facts[index];
        // 같은 클립은 앞의 것에서 이미 보았다. 빈 참조는 중복으로 보지 않는다.
        const usize first = clips[index].IsNull() ? index : composition.clips.IndexOf(clips[index]);
        if (first != index) {
            Invalid(issues, Issue::DuplicateClip, index, static_cast<uint32>(first));
            fact = facts[first];
            continue;
        }

        fact.first = index;

        Borrow<AnimationClip> borrow;
        const AnimationClip* const clip =
            FindAsset(registry, access, clips[index], Issue::MissingClip, index, borrow, issues);
        if (clip == nullptr) {
            continue;
        }

        if (hasSkeleton) {
            CheckClipSkeleton(registry, access, composition.skeleton.Handle(), *clip, index,
                              issues);
        }

        fact.length = AnimationClipLength(*clip);
        fact.rateScale = clip->rateScale;
        fact.additive = clip->additive.type;
        fact.isKnown = true;
    }

    return true;
}

// 세그먼트의 클립 범위가 규칙에 맞는지다. 클립을 모르면 그 길이와는 비교하지 않는다.
bool IsValidRange(const AnimationCompositionSegment& segment, const ClipFacts& clip) noexcept {
    const double length = clip.isKnown ? clip.length : UnknownLength;
    // 비교 방향 덕분에 NaN도 걸린다. 시작에는 허용 오차를 주지 않는다. 클립 끝에서 시작하면
    // 평가가 끝을 자른 뒤 남는 구간이 없다.
    return segment.clipStartTime >= 0.0f && segment.clipStartTime < segment.clipEndTime &&
           math::IsFinite(segment.clipEndTime) &&
           static_cast<double>(segment.clipStartTime) < length &&
           static_cast<double>(segment.clipEndTime) <= length + AnimationCompositionTimeTolerance;
}

// 세그먼트의 타임라인 길이다. 셀 수 없으면 UnknownLength다. 클립보다 긴 범위는 셀 수 있다.
double SegmentLength(const AnimationCompositionSegment& segment, const ClipFacts& clip,
                     bool isValidRate) noexcept {
    const bool isCountable = clip.isKnown && isValidRate && segment.loopCount != 0 &&
                             segment.clipStartTime < segment.clipEndTime &&
                             math::IsFinite(segment.clipStartTime) &&
                             math::IsFinite(segment.clipEndTime);
    return isCountable ? AnimationCompositionSegmentLength(segment, clip.rateScale) : UnknownLength;
}

// 트랙 하나의 세그먼트를 보고 트랙의 길이(모르면 UnknownLength)를 돌려준다.
double CheckSegments(const AnimationCompositionSlotTrack& track, uint32 trackIndex,
                     Span<ClipFacts> clips, Issues& issues) noexcept {
    double length = 0.0;
    const ClipFacts* first = nullptr;
    for (uint32 index = 0; index < track.segments.Size(); ++index) {
        const AnimationCompositionSegment& segment = track.segments[index];
        if (segment.clip >= clips.Size()) {
            Invalid(issues, Issue::SegmentClip, trackIndex, index);
            length = UnknownLength;
            continue;
        }

        ClipFacts& clip = clips[segment.clip];
        clips[clip.first].isUsed = true;
        if (!IsValidRange(segment, clip)) {
            Invalid(issues, Issue::SegmentRange, trackIndex, index);
        }

        const bool isValidRate =
            math::IsFinite(segment.playRate) && segment.playRate != 0.0f &&
            (!clip.isKnown || (math::IsFinite(clip.rateScale) && clip.rateScale != 0.0f));
        if (!isValidRate) {
            Invalid(issues, Issue::SegmentRate, trackIndex, index);
        }

        if (segment.loopCount == 0) {
            Invalid(issues, Issue::SegmentLoopCount, trackIndex, index);
        }

        if (clip.isKnown) {
            if (first == nullptr) {
                first = &clip;
            } else if (clip.additive != first->additive) {
                Invalid(issues, Issue::SegmentAdditiveType, trackIndex, index);
            }
        }

        length += SegmentLength(segment, clip, isValidRate);
    }

    return length;
}

// 트랙의 슬롯에 문제가 있으면 하나를 더한다. group은 앞의 트랙에서 처음 찾은 슬롯 그룹이고, 비어
// 있으면 이 트랙의 것을 쓴다.
void CheckSlot(Span<const AnimationCompositionSlotTrack> tracks, uint32 index,
               const Skeleton& skeleton, const NamePool& names, Optional<uint32>& group,
               Issues& issues) noexcept {
    const Name slot = tracks[index].slot;
    auto found = FindAnimationSlotGroup(skeleton, names, slot);
    if (!found) {
        if (found.Error() == ErrorCode::NotFound) {
            Invalid(issues, Issue::UnknownSlot, index);
        } else {
            issues.Fail(found.Error());
        }

        return;
    }

    for (uint32 earlier = 0; earlier < index; ++earlier) {
        if (tracks[earlier].slot == slot) {
            Invalid(issues, Issue::DuplicateSlot, index, earlier);
            return;
        }
    }

    if (!group.HasValue()) {
        group = found.Value();
    } else if (group.Value() != found.Value()) {
        Invalid(issues, Issue::SlotGroup, index);
    }
}

// 슬롯 트랙, 세그먼트, 쓰지 않는 클립, 길이를 보고 컴포지션 길이(가장 긴 트랙, 모르거나 틀리면
// UnknownLength)를 돌려준다. skeleton이 null이면 슬롯은 보지 않는다.
double CheckTracks(const AnimationComposition& composition, const Skeleton* skeleton,
                   const NamePool& names, Span<ClipFacts> clips, Issues& issues) noexcept {
    const Span<const AnimationCompositionSlotTrack> tracks = composition.slotTracks.View();
    if (tracks.IsEmpty()) {
        Invalid(issues, Issue::NoSlotTracks);
        return UnknownLength;
    }

    double length = 0.0;
    Optional<uint32> group;
    for (uint32 index = 0; index < tracks.Size(); ++index) {
        if (skeleton != nullptr) {
            CheckSlot(tracks, index, *skeleton, names, group, issues);
        }

        length = math::Max(length, CheckSegments(tracks[index], index, clips, issues));
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (clips[index].first == index && !clips[index].isUsed) {
            Invalid(issues, Issue::UnusedClip, index);
        }
    }

    if (length == UnknownLength) {
        return length;
    }

    // 재생은 길이를 float로 쓴다. 아주 짧으면 float에서 0이 된다.
    if (!(length <= static_cast<double>(NumericLimits<float>::Max()) &&
          static_cast<float>(length) > 0.0f)) {
        Invalid(issues, Issue::Length);
        return UnknownLength;
    }

    return length;
}

// length는 재생이 쓰는 float 길이다. double 길이와 비교하면 내림 때문에 길이가 0인 섹션이 통과할 수
// 있다.
void CheckSections(Span<const AnimationCompositionSection> sections, float length,
                   Issues& issues) noexcept {
    if (sections.IsEmpty()) {
        Invalid(issues, Issue::NoSections);
        return;
    }

    // 유한하지 않은 시간은 그 섹션만 틀린 것으로 알리고 다음 비교에 쓰지 않는다.
    float previous = 0.0f;
    for (uint32 index = 0; index < sections.Size(); ++index) {
        const AnimationCompositionSection& section = sections[index];
        if (!animation_detail::IsUsableName(section.name)) {
            Invalid(issues, Issue::SectionName, index);
        } else {
            for (uint32 earlier = 0; earlier < index; ++earlier) {
                if (sections[earlier].name == section.name) {
                    Invalid(issues, Issue::SectionName, index, earlier);
                    break;
                }
            }
        }

        // 비교 방향 덕분에 NaN도 걸린다.
        const bool ordered = index == 0 ? section.startTime == 0.0f : section.startTime > previous;
        if (!ordered || !(section.startTime < length)) {
            Invalid(issues, Issue::SectionTime, index);
        }

        if (math::IsFinite(section.startTime)) {
            previous = section.startTime;
        }
    }

    for (uint32 index = 0; index < sections.Size(); ++index) {
        const Name next = sections[index].nextSection;
        bool found = next.IsNone();
        for (const AnimationCompositionSection& section : sections) {
            found = found || section.name == next;
        }

        if (!found) {
            Invalid(issues, Issue::NextSection, index);
        }
    }
}

// 클립 규칙(이벤트·커브)의 문제 하나를 옮긴다. 할당 실패는 규칙 위반이 아니다.
void AddClipIssue(Issues& issues, Issue issue, const ClipDiagnostic& clip) noexcept {
    if (clip.issue == ClipIssue::None) {
        issues.Fail(clip.error);
        return;
    }

    issues.Add(AnimationCompositionDiagnostic{AssetDiagnosticCode::InvalidAnimationComposition,
                                              clip.error, issue, clip.issue, clip.index,
                                              clip.related, clip.settingsIssue});
}

// 클립 규칙을 보는 check(ClipIssueSink&)를 부르고 찾은 것을 issues로 옮긴다. 목록에 모으는 때만
// 배열을 할당한다.
template <class Check>
void CheckClipRules(Allocator& scratch, Issue issue, Issues& issues, Check&& check) noexcept {
    Array<ClipDiagnostic> all(scratch);
    animation_detail::ClipIssueSink found(issues.KeepsAll() ? &all : nullptr);
    check(found);
    ClipDiagnostic first;
    if (found.First(&first)) {
        return;
    }

    if (!issues.KeepsAll()) {
        AddClipIssue(issues, issue, first);
        return;
    }

    for (const ClipDiagnostic& diagnostic : all) {
        AddClipIssue(issues, issue, diagnostic);
    }

    if (found.Failure() != ErrorCode::None) {
        issues.Fail(found.Failure());
    }
}

void CheckBlendCurve(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle curve, uint32 index, Issues& issues) noexcept {
    if (curve.IsNull()) {
        Invalid(issues, Issue::BlendCurve, index);
        return;
    }

    Borrow<FloatCurveAsset> borrow;
    const FloatCurveAsset* const value =
        FindAsset(registry, access, curve, Issue::BlendCurve, index, borrow, issues);
    // 곡선은 첫 키부터 마지막 키까지를 읽으므로 키가 없으면 값을 정할 수 없다.
    if (value != nullptr && value->curve.Keys().IsEmpty()) {
        Invalid(issues, Issue::BlendCurve, index);
    }
}

// skeleton이 null이면 프로필은 보지 않는다.
void CheckBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                const Skeleton* skeleton, const AnimationCompositionBlend& blend, uint32 index,
                Issues& issues) noexcept {
    if (!math::IsFinite(blend.time) || blend.time < 0.0f) {
        Invalid(issues, Issue::BlendTime, index);
    }

    if (static_cast<uint32>(blend.easing) >= BlendEasingCount) {
        Invalid(issues, Issue::BlendEasingRange, index);
    }

    if (static_cast<uint32>(blend.mode) >= CompositionBlendModeCount) {
        Invalid(issues, Issue::BlendModeRange, index);
    }

    if (skeleton != nullptr && !blend.boneProfile.IsNone()) {
        const BoneBlendProfile* const profile =
            animation_detail::FindBlendProfile(*skeleton, blend.boneProfile);
        if (profile == nullptr || profile->mode == BoneBlendProfileMode::BlendMask) {
            Invalid(issues, Issue::BlendProfile, index);
        }
    }

    if (blend.easing == BlendEasing::Custom) {
        CheckBlendCurve(registry, access, blend.customCurve.Handle(), index, issues);
    }
}

// 배율, 시간 늘이기 커브, 동기 슬롯이다.
void CheckSettings(const AnimationComposition& composition, Issues& issues) noexcept {
    if (!math::IsFinite(composition.blendOutTriggerTime)) {
        Invalid(issues, Issue::BlendOutTriggerTime);
    }

    if (!math::IsFinite(composition.rateScale)) {
        Invalid(issues, Issue::RateScale);
    }

    bool hasStretchCurve = composition.timeStretchCurve.IsNone();
    for (const ClipCurve& curve : composition.curves) {
        hasStretchCurve = hasStretchCurve || curve.name == composition.timeStretchCurve;
    }

    if (!hasStretchCurve) {
        Invalid(issues, Issue::TimeStretchCurve);
    }

    // 트랙이 하나도 없는 것은 따로 알린다.
    bool hasSyncTrack = composition.slotTracks.IsEmpty() || composition.syncGroup.IsNone() ||
                        composition.syncSlot.IsNone();
    for (const AnimationCompositionSlotTrack& track : composition.slotTracks) {
        hasSyncTrack = hasSyncTrack || track.slot == composition.syncSlot;
    }

    if (!hasSyncTrack) {
        Invalid(issues, Issue::SyncSlot);
    }
}

// 4.3절 규칙을 모두 본다. 첫 문제를 돌려주는 것과 모두를 모으는 것이 이 함수를 함께 쓴다.
void Check(ObjectRegistry& registry, const ObjectAccessContext& access,
           const AnimationComposition& composition, Issues& issues) noexcept {
    const NamePool* names = registry.Names();
    if (names == nullptr) {
        issues.Fail(ErrorCode::InvalidArgument);
        return;
    }

    // 1. 스켈레톤.
    Borrow<Skeleton> borrow;
    const Skeleton* const skeleton =
        FindAsset(registry, access, composition.skeleton.Handle(), Issue::MissingSkeleton,
                  AnimationCompositionNoIndex, borrow, issues);

    // 2. 클립, 슬롯 트랙과 세그먼트, 안 쓰는 클립, 길이.
    Allocator& scratch = composition.clips.GetAllocator();
    Array<ClipFacts> clips(scratch);
    if (!CollectClips(registry, access, composition, skeleton != nullptr, clips, issues)) {
        return;
    }

    const double length = CheckTracks(composition, skeleton, *names, clips.View(), issues);

    // 3. 섹션, 이벤트, 커브.
    CheckSections(composition.sections.View(), static_cast<float>(length), issues);
    animation_detail::ClipEventRules rules;
    rules.length = length;
    rules.tolerance = AnimationCompositionTimeTolerance;
    rules.allowImmediate = true;
    rules.skeleton = skeleton;
#if ROCKS_WITH_EDITOR_DATA
    rules.tracks = composition.eventTracks.Size();
#endif
    CheckClipRules(scratch, Issue::Event, issues,
                   [&](animation_detail::ClipIssueSink& found) noexcept {
                       animation_detail::CheckClipEvents(composition.events.View(), rules, found);
                   });
    CheckClipRules(scratch, Issue::Curve, issues,
                   [&](animation_detail::ClipIssueSink& found) noexcept {
                       animation_detail::CheckCurveNames(composition.curves.View(), scratch, found);
                   });

    // 4. 블렌드와 배율.
    CheckBlend(registry, access, skeleton, composition.blendIn, 0, issues);
    CheckBlend(registry, access, skeleton, composition.blendOut, 1, issues);
    CheckSettings(composition, issues);
}

} // namespace animation_composition_validation

Result<void> ValidateAnimationComposition(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const AnimationComposition& composition,
                                          AnimationCompositionDiagnostic* failure) noexcept {
    animation_composition_validation::Issues issues;
    animation_composition_validation::Check(registry, access, composition, issues);
    return issues.First(failure);
}

Result<void>
CollectAnimationCompositionIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const AnimationComposition& composition,
                                  Array<AnimationCompositionDiagnostic>& all) noexcept {
    all.Clear();
    animation_composition_validation::Issues issues(&all);
    animation_composition_validation::Check(registry, access, composition, issues);
    if (issues.Failure() == ErrorCode::None) {
        return Result<void>::Success();
    }

    all.Clear();
    return Result<void>::Failure(issues.Failure());
}

const char* AnimationCompositionIssueName(AnimationCompositionIssue issue) noexcept {
    switch (issue) {
    case AnimationCompositionIssue::None:
        return "None";
    case AnimationCompositionIssue::MissingSkeleton:
        return "MissingSkeleton";
    case AnimationCompositionIssue::MissingClip:
        return "MissingClip";
    case AnimationCompositionIssue::DuplicateClip:
        return "DuplicateClip";
    case AnimationCompositionIssue::ClipSkeleton:
        return "ClipSkeleton";
    case AnimationCompositionIssue::BaseClip:
        return "BaseClip";
    case AnimationCompositionIssue::ClipPlayback:
        return "ClipPlayback";
    case AnimationCompositionIssue::NoSlotTracks:
        return "NoSlotTracks";
    case AnimationCompositionIssue::UnknownSlot:
        return "UnknownSlot";
    case AnimationCompositionIssue::DuplicateSlot:
        return "DuplicateSlot";
    case AnimationCompositionIssue::SlotGroup:
        return "SlotGroup";
    case AnimationCompositionIssue::SegmentClip:
        return "SegmentClip";
    case AnimationCompositionIssue::SegmentRange:
        return "SegmentRange";
    case AnimationCompositionIssue::SegmentRate:
        return "SegmentRate";
    case AnimationCompositionIssue::SegmentLoopCount:
        return "SegmentLoopCount";
    case AnimationCompositionIssue::SegmentAdditiveType:
        return "SegmentAdditiveType";
    case AnimationCompositionIssue::UnusedClip:
        return "UnusedClip";
    case AnimationCompositionIssue::Length:
        return "Length";
    case AnimationCompositionIssue::NoSections:
        return "NoSections";
    case AnimationCompositionIssue::SectionName:
        return "SectionName";
    case AnimationCompositionIssue::SectionTime:
        return "SectionTime";
    case AnimationCompositionIssue::NextSection:
        return "NextSection";
    case AnimationCompositionIssue::Event:
        return "Event";
    case AnimationCompositionIssue::Curve:
        return "Curve";
    case AnimationCompositionIssue::BlendTime:
        return "BlendTime";
    case AnimationCompositionIssue::BlendEasingRange:
        return "BlendEasingRange";
    case AnimationCompositionIssue::BlendModeRange:
        return "BlendModeRange";
    case AnimationCompositionIssue::BlendCurve:
        return "BlendCurve";
    case AnimationCompositionIssue::BlendProfile:
        return "BlendProfile";
    case AnimationCompositionIssue::BlendOutTriggerTime:
        return "BlendOutTriggerTime";
    case AnimationCompositionIssue::RateScale:
        return "RateScale";
    case AnimationCompositionIssue::TimeStretchCurve:
        return "TimeStretchCurve";
    case AnimationCompositionIssue::SyncSlot:
        return "SyncSlot";
    case AnimationCompositionIssue::Parent:
        return "Parent";
    case AnimationCompositionIssue::Substitution:
        return "Substitution";
    }

    return "Unknown";
}

AssetDiagnostic ToAssetDiagnostic(const AnimationCompositionDiagnostic& diagnostic,
                                  AssetId asset) noexcept {
    AssetDiagnostic out;
    out.code = diagnostic.code;
    out.error = diagnostic.error;
    out.asset = asset;
    out.detail = diagnostic.index == AnimationCompositionNoIndex ? 0 : diagnostic.index;
    return out;
}

} // namespace rocks
