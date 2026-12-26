#include "../AnimationInternal.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Animation/Skeleton.generated.h>
#include <Base/Compiler.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <Object/ObjectRegistry.h>

// 애니메이션 컴포지션 검증이다(Docs/Design/AnimationComposition 4.3절).
namespace rocks {
namespace animation_composition_validation {

using Issue = AnimationCompositionIssue;

// 클립에서 읽은 값과 세그먼트가 썼는지다.
struct ClipFacts {
    double length = 0.0;
    float rateScale = 1.0f;
    AdditiveType additive = AdditiveType::None;
    bool used = false;
};

Result<void> Fail(AnimationCompositionDiagnostic* failure, AssetDiagnosticCode code,
                  ErrorCode error, Issue issue, uint32 index = AnimationCompositionNoIndex,
                  uint32 related = AnimationCompositionNoIndex,
                  ClipIssue clipIssue = ClipIssue::None) noexcept {
    if (failure != nullptr) {
        *failure = AnimationCompositionDiagnostic{code, error, issue, clipIssue, index, related};
    }

    return Result<void>::Failure(error);
}

// 규칙 위반이다.
Result<void> Invalid(AnimationCompositionDiagnostic* failure, Issue issue,
                     uint32 index = AnimationCompositionNoIndex,
                     uint32 related = AnimationCompositionNoIndex) noexcept {
    return Fail(failure, AssetDiagnosticCode::InvalidAnimationComposition,
                ErrorCode::InvalidArgument, issue, index, related);
}

// 비었거나 풀리지 않는 참조다.
Result<void> Missing(AnimationCompositionDiagnostic* failure, ErrorCode error, Issue issue,
                     uint32 index = AnimationCompositionNoIndex) noexcept {
    return Fail(failure, AssetDiagnosticCode::MissingDependency, error, issue, index);
}

// 할당·이름 pool 오류다(규칙 위반이 아니다).
Result<void> Failed(AnimationCompositionDiagnostic* failure, ErrorCode error) noexcept {
    return Fail(failure, AssetDiagnosticCode::None, error, Issue::None);
}

// 가산 클립의 기준 클립이 같은 스켈레톤을 쓰는지 본다. index는 가산 클립 번호다.
Result<void> CheckBaseClip(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const AnimationComposition& composition, const AnimationClip& clip,
                           uint32 index, AnimationCompositionDiagnostic* failure) noexcept {
    auto matched = animation_detail::HasMatchingBaseClip(registry, access, clip,
                                                         composition.skeleton.Handle());
    if (!matched) {
        return Missing(failure, matched.Error(), Issue::BaseClip, index);
    }

    return matched.Value() ? Result<void>::Success() : Invalid(failure, Issue::BaseClip, index);
}

Result<void> CollectClips(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const AnimationComposition& composition, Array<ClipFacts>& facts,
                          AnimationCompositionDiagnostic* failure) noexcept {
    const Span<const ObjectHandle> clips = composition.clips.View();
    if (auto reserved = facts.TryReserve(clips.Size()); !reserved) {
        return Failed(failure, reserved.Error());
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (clips[index].IsNull()) {
            return Missing(failure, ErrorCode::InvalidArgument, Issue::MissingClip, index);
        }

        const usize first = composition.clips.IndexOf(clips[index]);
        if (first != index) {
            return Invalid(failure, Issue::DuplicateClip, index, static_cast<uint32>(first));
        }

        auto borrowed = registry.Resolve<AnimationClip>(access, clips[index]);
        if (!borrowed) {
            return Missing(failure, borrowed.Error(), Issue::MissingClip, index);
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Missing(failure, value.Error(), Issue::MissingClip, index);
        }

        const AnimationClip& clip = *value.Value();
        if (clip.skeleton.Handle() != composition.skeleton.Handle()) {
            return Invalid(failure, Issue::ClipSkeleton, index);
        }

        if (auto checked = CheckBaseClip(registry, access, composition, clip, index, failure);
            !checked) {
            return checked;
        }

        ClipFacts fact;
        fact.length = AnimationClipLength(clip);
        fact.rateScale = clip.rateScale;
        fact.additive = clip.additive.type;
        // 자리를 이미 잡아 실패하지 않는다.
        (void)facts.TryPushBack(fact);
    }

    return Result<void>::Success();
}

// 트랙 하나의 세그먼트를 보고 길이를 length에 쓴다.
Result<void> CheckSegments(const AnimationCompositionSlotTrack& track, uint32 trackIndex,
                           Span<ClipFacts> clips, double& length,
                           AnimationCompositionDiagnostic* failure) noexcept {
    length = 0.0;
    AdditiveType additive = AdditiveType::None;
    for (uint32 index = 0; index < track.segments.Size(); ++index) {
        const AnimationCompositionSegment& segment = track.segments[index];
        if (segment.clip >= clips.Size()) {
            return Invalid(failure, Issue::SegmentClip, trackIndex, index);
        }

        ClipFacts& clip = clips[segment.clip];
        clip.used = true;
        // 비교 방향 덕분에 NaN도 걸린다. 시작에는 허용 오차를 주지 않는다. 클립 끝에서 시작하면
        // 평가가 끝을 자른 뒤 남는 구간이 없다.
        const bool ordered = segment.clipStartTime >= 0.0f &&
                             segment.clipStartTime < segment.clipEndTime &&
                             static_cast<double>(segment.clipStartTime) < clip.length;
        if (!ordered || !(static_cast<double>(segment.clipEndTime) <=
                          clip.length + AnimationCompositionTimeTolerance)) {
            return Invalid(failure, Issue::SegmentRange, trackIndex, index);
        }

        if (!math::IsFinite(segment.playRate) || !math::IsFinite(clip.rateScale) ||
            segment.playRate == 0.0f || clip.rateScale == 0.0f) {
            return Invalid(failure, Issue::SegmentRate, trackIndex, index);
        }

        if (segment.loopCount == 0) {
            return Invalid(failure, Issue::SegmentLoopCount, trackIndex, index);
        }

        if (index == 0) {
            additive = clip.additive;
        } else if (clip.additive != additive) {
            return Invalid(failure, Issue::SegmentAdditiveType, trackIndex, index);
        }

        length += AnimationCompositionSegmentLength(segment, clip.rateScale);
    }

    return Result<void>::Success();
}

// 슬롯 트랙과 세그먼트를 보고 컴포지션 길이(가장 긴 트랙)를 length에 쓴다.
Result<void> CheckTracks(const AnimationComposition& composition, const Skeleton& skeleton,
                         const NamePool& names, Span<ClipFacts> clips, double& length,
                         AnimationCompositionDiagnostic* failure) noexcept {
    length = 0.0;
    if (composition.slotTracks.IsEmpty()) {
        return Invalid(failure, Issue::NoSlotTracks);
    }

    uint32 firstGroup = ImplicitAnimationSlotGroup;
    for (uint32 index = 0; index < composition.slotTracks.Size(); ++index) {
        const AnimationCompositionSlotTrack& track = composition.slotTracks[index];
        auto group = FindAnimationSlotGroup(skeleton, names, track.slot);
        if (!group) {
            return group.Error() == ErrorCode::NotFound
                       ? Invalid(failure, Issue::UnknownSlot, index)
                       : Failed(failure, group.Error());
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (composition.slotTracks[earlier].slot == track.slot) {
                return Invalid(failure, Issue::DuplicateSlot, index, earlier);
            }
        }

        if (index == 0) {
            firstGroup = group.Value();
        } else if (group.Value() != firstGroup) {
            return Invalid(failure, Issue::SlotGroup, index);
        }

        double trackLength = 0.0;
        if (auto checked = CheckSegments(track, index, clips, trackLength, failure); !checked) {
            return checked;
        }

        length = math::Max(length, trackLength);
    }

    return Result<void>::Success();
}

// length는 재생이 쓰는 float 길이다. double 길이와 비교하면 내림 때문에 길이가 0인 섹션이 통과할 수
// 있다.
Result<void> CheckSections(Span<const AnimationCompositionSection> sections, float length,
                           AnimationCompositionDiagnostic* failure) noexcept {
    if (sections.IsEmpty()) {
        return Invalid(failure, Issue::NoSections);
    }

    for (uint32 index = 0; index < sections.Size(); ++index) {
        const AnimationCompositionSection& section = sections[index];
        if (!animation_detail::IsUsableName(section.name)) {
            return Invalid(failure, Issue::SectionName, index);
        }

        for (uint32 earlier = 0; earlier < index; ++earlier) {
            if (sections[earlier].name == section.name) {
                return Invalid(failure, Issue::SectionName, index, earlier);
            }
        }

        // 비교 방향 덕분에 NaN도 걸린다.
        const bool ordered = index == 0 ? section.startTime == 0.0f
                                        : section.startTime > sections[index - 1].startTime;
        if (!ordered || !(section.startTime < length)) {
            return Invalid(failure, Issue::SectionTime, index);
        }
    }

    for (uint32 index = 0; index < sections.Size(); ++index) {
        const Name next = sections[index].nextSection;
        bool found = next.IsNone();
        for (const AnimationCompositionSection& section : sections) {
            found = found || section.name == next;
        }

        if (!found) {
            return Invalid(failure, Issue::NextSection, index);
        }
    }

    return Result<void>::Success();
}

// 클립 규칙(이벤트·커브)의 실패를 옮긴다. 할당 실패는 규칙 위반이 아니다.
Result<void> FailFromClip(AnimationCompositionDiagnostic* failure, Issue issue,
                          const ClipDiagnostic& clip, ErrorCode error) noexcept {
    return clip.issue == ClipIssue::None
               ? Failed(failure, error)
               : Fail(failure, AssetDiagnosticCode::InvalidAnimationComposition, error, issue,
                      clip.index, clip.related, clip.issue);
}

Result<void> CheckBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                        const Skeleton& skeleton, const AnimationCompositionBlend& blend,
                        uint32 index, AnimationCompositionDiagnostic* failure) noexcept {
    if (!math::IsFinite(blend.time) || blend.time < 0.0f) {
        return Invalid(failure, Issue::BlendTime, index);
    }

    if (static_cast<uint32>(blend.easing) >= BlendEasingCount) {
        return Invalid(failure, Issue::BlendEasingRange, index);
    }

    if (static_cast<uint32>(blend.mode) >= CompositionBlendModeCount) {
        return Invalid(failure, Issue::BlendModeRange, index);
    }

    if (!blend.boneProfile.IsNone()) {
        const BoneBlendProfile* const profile =
            animation_detail::FindBlendProfile(skeleton, blend.boneProfile);
        if (profile == nullptr || profile->mode == BoneBlendProfileMode::BlendMask) {
            return Invalid(failure, Issue::BlendProfile, index);
        }
    }

    if (blend.easing != BlendEasing::Custom) {
        return Result<void>::Success();
    }

    if (blend.customCurve.Handle().IsNull()) {
        return Invalid(failure, Issue::BlendCurve, index);
    }

    auto borrowed = registry.Resolve<FloatCurveAsset>(access, blend.customCurve.Handle());
    if (!borrowed) {
        return Missing(failure, borrowed.Error(), Issue::BlendCurve, index);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Missing(failure, value.Error(), Issue::BlendCurve, index);
    }

    // 곡선은 첫 키부터 마지막 키까지를 읽으므로 키가 없으면 값을 정할 수 없다.
    return value.Value()->curve.Keys().IsEmpty() ? Invalid(failure, Issue::BlendCurve, index)
                                                 : Result<void>::Success();
}

} // namespace animation_composition_validation

Result<void> ValidateAnimationComposition(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const AnimationComposition& composition,
                                          AnimationCompositionDiagnostic* failure) noexcept {
    using namespace animation_composition_validation;
    const NamePool* names = registry.Names();
    if (names == nullptr) {
        return Failed(failure, ErrorCode::InvalidArgument);
    }

    // 1. 스켈레톤.
    const ObjectHandle skeletonHandle = composition.skeleton.Handle();
    if (skeletonHandle.IsNull()) {
        return Missing(failure, ErrorCode::InvalidArgument, Issue::MissingSkeleton);
    }

    auto skeletonBorrow = registry.Resolve<Skeleton>(access, skeletonHandle);
    if (!skeletonBorrow) {
        return Missing(failure, skeletonBorrow.Error(), Issue::MissingSkeleton);
    }

    auto skeleton = skeletonBorrow.Value().Get();
    if (!skeleton) {
        return Missing(failure, skeleton.Error(), Issue::MissingSkeleton);
    }

    // 2. 클립, 슬롯 트랙과 세그먼트, 안 쓰는 클립, 길이.
    Allocator& scratch = composition.clips.GetAllocator();
    Array<ClipFacts> clips(scratch);
    if (auto collected = CollectClips(registry, access, composition, clips, failure); !collected) {
        return collected;
    }

    double length = 0.0;
    if (auto checked =
            CheckTracks(composition, *skeleton.Value(), *names, clips.View(), length, failure);
        !checked) {
        return checked;
    }

    for (uint32 index = 0; index < clips.Size(); ++index) {
        if (!clips[index].used) {
            return Invalid(failure, Issue::UnusedClip, index);
        }
    }

    // 재생은 길이를 float로 쓴다. 아주 짧으면 float에서 0이 된다.
    if (!(length <= static_cast<double>(NumericLimits<float>::Max()) &&
          static_cast<float>(length) > 0.0f)) {
        return Invalid(failure, Issue::Length);
    }

    // 3. 섹션, 이벤트, 커브.
    if (auto checked =
            CheckSections(composition.sections.View(), static_cast<float>(length), failure);
        !checked) {
        return checked;
    }

    animation_detail::ClipEventRules rules;
    rules.length = length;
    rules.tolerance = AnimationCompositionTimeTolerance;
    rules.allowImmediate = true;
#if ROCKS_WITH_EDITOR_DATA
    rules.tracks = composition.eventTracks.Size();
#endif
    ClipDiagnostic clipFailure;
    if (auto checked =
            animation_detail::CheckClipEvents(composition.events.View(), rules, &clipFailure);
        !checked) {
        return FailFromClip(failure, Issue::Event, clipFailure, checked.Error());
    }

    if (auto checked =
            animation_detail::CheckCurveNames(composition.curves.View(), scratch, &clipFailure);
        !checked) {
        return FailFromClip(failure, Issue::Curve, clipFailure, checked.Error());
    }

    // 4. 블렌드와 배율.
    if (auto checked =
            CheckBlend(registry, access, *skeleton.Value(), composition.blendIn, 0, failure);
        !checked) {
        return checked;
    }

    if (auto checked =
            CheckBlend(registry, access, *skeleton.Value(), composition.blendOut, 1, failure);
        !checked) {
        return checked;
    }

    if (!math::IsFinite(composition.blendOutTriggerTime)) {
        return Invalid(failure, Issue::BlendOutTriggerTime);
    }

    if (!math::IsFinite(composition.rateScale)) {
        return Invalid(failure, Issue::RateScale);
    }

    bool hasStretchCurve = composition.timeStretchCurve.IsNone();
    for (const ClipCurve& curve : composition.curves) {
        hasStretchCurve = hasStretchCurve || curve.name == composition.timeStretchCurve;
    }

    if (!hasStretchCurve) {
        return Invalid(failure, Issue::TimeStretchCurve);
    }

    bool hasSyncTrack = composition.syncGroup.IsNone() || composition.syncSlot.IsNone();
    for (const AnimationCompositionSlotTrack& track : composition.slotTracks) {
        hasSyncTrack = hasSyncTrack || track.slot == composition.syncSlot;
    }

    return hasSyncTrack ? Result<void>::Success() : Invalid(failure, Issue::SyncSlot);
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
