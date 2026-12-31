#include "AnimationInternal.h"

#include <Animation/ClipAttributes.h>
#include <Animation/ClipEventSettingsRule.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>

// 클립 설정·이벤트·동기 마커·커브 검증과 정렬, 클립 진단 이름이다
// (Docs/Design/MeshAnimationAssets 7.1·7.3·7.5절, UE FAnimNotifyEvent::operator<·
// UAnimSequence::SortSyncMarkers).
namespace rocks {

namespace {

// 유한하고 [0, length] 안인지다(float 시간을 double 길이와 비교한다).
bool InClip(float time, double length) noexcept {
    return math::IsFinite(time) && time >= 0.0f && static_cast<double>(time) <= length;
}

// track이 0 이상이고 eventTracks가 있으면 그 범위인지다(7.5절 11).
bool ValidTrack(int32 track, usize tracks) noexcept {
    return track >= 0 && (tracks == 0 || static_cast<usize>(track) < tracks);
}

// 짧은 배열의 안정 삽입 정렬이다.
template <class T, class Before>
void StableSort(Array<T>& values, Before&& before) noexcept {
    for (usize at = 1; at < values.Size(); ++at) {
        for (usize back = at; back > 0 && before(values[back], values[back - 1]); --back) {
            T moved = Move(values[back]);
            values[back] = Move(values[back - 1]);
            values[back - 1] = Move(moved);
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> ValidateClipCurves(const ClipSourceData& source, Allocator& scratch,
                                ClipDiagnostic* failure) noexcept {
    // 변환 커브의 진단 번호는 그 배열 번호다(issue가 묶음을 가른다 — 이름 판정은 같은 규칙).
    animation_detail::ClipIssueSink issues;
    animation_detail::CheckCurveNames(source.curves.View(), scratch, issues);
    animation_detail::CheckCurveNames(source.transformCurves.View(), scratch, issues);
    if (auto checked = issues.First(failure); !checked) {
        return checked;
    }

    for (uint32 index = 0; index < source.transformCurves.Size(); ++index) {
        const ClipTransformCurve& curve = source.transformCurves[index];
        if (curve.channels.Size() != ClipTransformCurveChannels) {
            return animation_detail::ClipInvalid(failure, ClipIssue::TransformCurveChannels, index);
        }
    }

    return Result<void>::Success();
}

Result<void> ValidateEvents(const AnimationClip& clip, double length,
                            ClipDiagnostic* failure) noexcept {
    // 트랙 목록이 비면 track은 0 이상만 본다(ValidTrack).
    const usize tracks = clip.eventTracks.Size();
    animation_detail::ClipEventRules rules;
    rules.length = length;
    rules.tracks = tracks;
    animation_detail::ClipIssueSink issues;
    animation_detail::CheckClipEvents(clip.events.View(), rules, issues);
    if (auto checked = issues.First(failure); !checked) {
        return checked;
    }

    for (uint32 index = 0; index < clip.syncMarkers.Size(); ++index) {
        const ClipSyncMarker& marker = clip.syncMarkers[index];
        if (!animation_detail::IsUsableName(marker.name)) {
            return animation_detail::ClipInvalid(failure, ClipIssue::InvalidSyncMarker, index);
        }

        if (!InClip(marker.time, length)) {
            return animation_detail::ClipInvalid(failure, ClipIssue::SyncMarkerTime, index);
        }

        if (!ValidTrack(marker.track, tracks)) {
            return animation_detail::ClipInvalid(failure, ClipIssue::SyncMarkerTrack, index);
        }

        if (index != 0 && marker.time < clip.syncMarkers[index - 1].time) {
            return animation_detail::ClipInvalid(failure, ClipIssue::SyncMarkerOrder, index,
                                                 index - 1);
        }
    }

    return Result<void>::Success();
}
#endif

} // namespace

void animation_detail::CheckClipEventSettings(const ClipEvent& event, uint32 index,
                                              const Skeleton* skeleton,
                                              ClipIssueSink& issues) noexcept {
    const char* const broken = FindClipEventSettingsIssue(event, skeleton);
    if (broken == nullptr) {
        return;
    }

    ClipDiagnostic diagnostic;
    diagnostic.code = AssetDiagnosticCode::InvalidClipData;
    diagnostic.error = ErrorCode::InvalidArgument;
    diagnostic.issue = ClipIssue::EventSettings;
    diagnostic.index = index;
    diagnostic.settingsIssue = broken;
    issues.Add(diagnostic);
}

void animation_detail::CheckClipEvents(Span<const ClipEvent> events, const ClipEventRules& rules,
                                       ClipIssueSink& issues) noexcept {
    const double limit = rules.length + rules.tolerance;
    for (uint32 index = 0; index < events.Size(); ++index) {
        const ClipEvent& event = events[index];
        // 시간이 틀리면 끝도 틀리므로 하나만 알린다.
        if (!InClip(event.time, limit)) {
            AddClipIssue(issues, ClipIssue::EventTime, index);
        } else if (!math::IsFinite(event.duration) || event.duration < 0.0f ||
                   static_cast<double>(event.time) + event.duration > limit) {
            AddClipIssue(issues, ClipIssue::EventDuration, index);
        }

        if (!(event.triggerChance >= 0.0f && event.triggerChance <= 1.0f)) {
            AddClipIssue(issues, ClipIssue::EventChance, index);
        }

        if (!math::IsFinite(event.triggerWeightThreshold) || event.filterLod < 0) {
            AddClipIssue(issues, ClipIssue::EventFilter, index);
        }

        if (!ValidTrack(event.track, rules.tracks)) {
            AddClipIssue(issues, ClipIssue::EventTrack, index);
        }

        if (event.immediate && !rules.allowImmediate) {
            AddClipIssue(issues, ClipIssue::ImmediateEvent, index);
        }

        CheckClipEventSettings(event, index, rules.skeleton, issues);

        if (index != 0 && IsClipEventBefore(event, events[index - 1])) {
            AddClipIssue(issues, ClipIssue::EventOrder, index, index - 1);
        }
    }
}

Result<void> ValidateClipEventSettings(Span<const ClipEvent> events, const Skeleton& skeleton,
                                       ClipDiagnostic* failure) noexcept {
    animation_detail::ClipIssueSink issues;
    for (uint32 index = 0; index < events.Size(); ++index) {
        animation_detail::CheckClipEventSettings(events[index], index, &skeleton, issues);
    }

    return issues.First(failure);
}

ObjectHandle AnimationClipBaseClip(const AnimationClip& clip) noexcept {
    const bool usesClip = clip.additive.type != AdditiveType::None &&
                          (clip.additive.basePose == AdditiveBasePose::Scaled ||
                           clip.additive.basePose == AdditiveBasePose::Frame);
    return usesClip ? clip.additive.basePoseClip.Handle() : ObjectHandle{};
}

double AnimationClipLength(const AnimationClip& clip) noexcept {
    if (clip.playback.sampleCount != 0) {
        return clip.playback.sampleRate.AsSeconds(
            FrameTime(FrameNumber(static_cast<int32>(clip.playback.sampleCount - 1))));
    }

#if ROCKS_WITH_EDITOR_DATA
    return clip.source.frameRate.AsSeconds(
        FrameTime(FrameNumber(static_cast<int32>(clip.source.frameCount))));
#else
    return 0.0;
#endif
}

FrameRate PlatformFrameRate::Resolve(Name platform) const noexcept {
    const FrameRate* found = platform.IsNone() ? nullptr : overrides.Find(platform);
    return found != nullptr ? *found : defaultRate;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> ValidateAnimationClip(const AnimationClip& clip, Allocator& scratch,
                                   ClipDiagnostic* failure) noexcept {
    const ClipSourceData& source = clip.source;
    if (source.frameRate.AsDecimal() > ClipMaxFrameRate) {
        return animation_detail::ClipInvalid(failure, ClipIssue::FrameRateTooHigh);
    }

    if (source.frameCount > ClipMaxFrames) {
        return animation_detail::ClipFail(failure, AssetDiagnosticCode::InvalidClipData,
                                          ErrorCode::CapacityExceeded, ClipIssue::TooManyFrames);
    }

    if (auto valid = ValidateClipCurves(source, scratch, failure); !valid) {
        return valid;
    }

    const double length =
        source.frameRate.AsSeconds(FrameTime(FrameNumber(static_cast<int32>(source.frameCount))));
    if (auto valid = ValidateClipAttributes(source.attributes.View(), length, failure); !valid) {
        return valid;
    }

    if (auto valid = ValidateEvents(clip, length, failure); !valid) {
        return valid;
    }

    if (!math::IsFinite(clip.rateScale)) {
        return animation_detail::ClipInvalid(failure, ClipIssue::RateScale);
    }

    if (clip.additive.basePoseFrame < 0) {
        return animation_detail::ClipInvalid(failure, ClipIssue::BasePoseFrame);
    }

    if (clip.targetFrameRate.defaultRate.AsDecimal() > ClipMaxFrameRate) {
        return animation_detail::ClipInvalid(failure, ClipIssue::TargetFrameRateTooHigh);
    }

    uint32 index = 0;
    for (const auto& entry : clip.targetFrameRate.overrides) {
        if (entry.value.AsDecimal() > ClipMaxFrameRate) {
            return animation_detail::ClipInvalid(failure, ClipIssue::TargetFrameRateTooHigh, index);
        }

        ++index;
    }

    return Result<void>::Success();
}
#endif

void SortClipEvents(AnimationClip& clip) noexcept {
    SortClipEvents(clip.events);
}

void SortClipEvents(Array<ClipEvent>& events) noexcept {
    StableSort(events, IsClipEventBefore);
}

bool IsClipEventBefore(const ClipEvent& a, const ClipEvent& b) noexcept {
    return a.time < b.time || (a.time == b.time && a.track < b.track);
}

void SortClipSyncMarkers(AnimationClip& clip) noexcept {
    StableSort(clip.syncMarkers, [](const ClipSyncMarker& a, const ClipSyncMarker& b) noexcept {
        return a.time < b.time;
    });
}

const char* ClipIssueName(ClipIssue issue) noexcept {
    switch (issue) {
    case ClipIssue::None:
        return "None";
    case ClipIssue::FrameRateTooHigh:
        return "FrameRateTooHigh";
    case ClipIssue::TooManyFrames:
        return "TooManyFrames";
    case ClipIssue::TooManyTracks:
        return "TooManyTracks";
    case ClipIssue::InvalidTrackName:
        return "InvalidTrackName";
    case ClipIssue::TrackKeyCount:
        return "TrackKeyCount";
    case ClipIssue::NonFiniteKey:
        return "NonFiniteKey";
    case ClipIssue::RotationNotNormalized:
        return "RotationNotNormalized";
    case ClipIssue::DuplicateTrack:
        return "DuplicateTrack";
    case ClipIssue::TrackOrder:
        return "TrackOrder";
    case ClipIssue::BulkUnreadable:
        return "BulkUnreadable";
    case ClipIssue::BulkLength:
        return "BulkLength";
    case ClipIssue::TrackBoneLength:
        return "TrackBoneLength";
    case ClipIssue::NoSamples:
        return "NoSamples";
    case ClipIssue::InvalidCurveName:
        return "InvalidCurveName";
    case ClipIssue::DuplicateCurve:
        return "DuplicateCurve";
    case ClipIssue::TransformCurveChannels:
        return "TransformCurveChannels";
    case ClipIssue::EventTime:
        return "EventTime";
    case ClipIssue::EventDuration:
        return "EventDuration";
    case ClipIssue::EventChance:
        return "EventChance";
    case ClipIssue::EventFilter:
        return "EventFilter";
    case ClipIssue::EventTrack:
        return "EventTrack";
    case ClipIssue::EventOrder:
        return "EventOrder";
    case ClipIssue::ImmediateEvent:
        return "ImmediateEvent";
    case ClipIssue::EventSettings:
        return "EventSettings";
    case ClipIssue::InvalidSyncMarker:
        return "InvalidSyncMarker";
    case ClipIssue::SyncMarkerTime:
        return "SyncMarkerTime";
    case ClipIssue::SyncMarkerTrack:
        return "SyncMarkerTrack";
    case ClipIssue::SyncMarkerOrder:
        return "SyncMarkerOrder";
    case ClipIssue::RateScale:
        return "RateScale";
    case ClipIssue::BasePoseFrame:
        return "BasePoseFrame";
    case ClipIssue::TargetFrameRateTooHigh:
        return "TargetFrameRateTooHigh";
    case ClipIssue::IncompatibleTargetFrameRate:
        return "IncompatibleTargetFrameRate";
    case ClipIssue::TrackBoneIndex:
        return "TrackBoneIndex";
    case ClipIssue::DuplicateTrackBone:
        return "DuplicateTrackBone";
    case ClipIssue::UnknownBoneTrack:
        return "UnknownBoneTrack";
    case ClipIssue::TooManyAttributes:
        return "TooManyAttributes";
    case ClipIssue::InvalidAttributeName:
        return "InvalidAttributeName";
    case ClipIssue::InvalidAttributeType:
        return "InvalidAttributeType";
    case ClipIssue::DuplicateAttribute:
        return "DuplicateAttribute";
    case ClipIssue::AttributeKeyCount:
        return "AttributeKeyCount";
    case ClipIssue::AttributeKeyTime:
        return "AttributeKeyTime";
    case ClipIssue::NonFiniteAttributeKey:
        return "NonFiniteAttributeKey";
    case ClipIssue::AttributeRotationNotNormalized:
        return "AttributeRotationNotNormalized";
    case ClipIssue::AttributeTextTooLong:
        return "AttributeTextTooLong";
    case ClipIssue::UnknownAttributeBone:
        return "UnknownAttributeBone";
    }

    return "Unknown";
}

AssetDiagnostic ToAssetDiagnostic(const ClipDiagnostic& diagnostic, AssetId asset) noexcept {
    AssetDiagnostic out;
    out.code = diagnostic.code;
    out.error = diagnostic.error;
    out.asset = asset;
    out.detail = diagnostic.index == ClipNoIndex ? 0 : diagnostic.index;
    return out;
}

} // namespace rocks
