#include "AnimationTimelinePreferences.h"

#include <EditorAnimation/AnimationTimelineUserSettings.generated.h>

namespace rocks::editor {

namespace animation_timeline_preferences {

// 설정 필드의 사용자 층 경로다(AnimationTimelineUserSettings의 Settings 지정자, 필드 이름과 같다).
constexpr StringView TimeFormatTarget = "Editor.AnimationTimeline.timeFormat";
constexpr StringView SnapToFramesTarget = "Editor.AnimationTimeline.snapToFrames";
constexpr StringView SnapToSectionsTarget = "Editor.AnimationTimeline.snapToSections";
constexpr StringView SnapToSegmentsTarget = "Editor.AnimationTimeline.snapToSegments";
constexpr StringView SnapToEventsTarget = "Editor.AnimationTimeline.snapToEvents";
constexpr StringView ShowCurveKeysTarget = "Editor.AnimationTimeline.showCurveKeys";
constexpr StringView ShowTimingSectionsTarget = "Editor.AnimationTimeline.showTimingSections";
constexpr StringView ShowTimingEventsTarget = "Editor.AnimationTimeline.showTimingEvents";
constexpr StringView ShowTimingEventEndsTarget = "Editor.AnimationTimeline.showTimingEventEnds";
constexpr StringView ShowTimingImmediateEventsTarget =
    "Editor.AnimationTimeline.showTimingImmediateEvents";
constexpr StringView ShowTimingInTracksTarget = "Editor.AnimationTimeline.showTimingInTracks";

} // namespace animation_timeline_preferences

AnimationTimelineOptions AnimationTimelinePreferences::Options() const noexcept {
    const AnimationTimelineUserSettings& values = Values();
    return {.display = values.timeFormat == AnimationTimelineTimeFormat::Seconds
                           ? ui::TimeDisplay::Seconds
                           : ui::TimeDisplay::Frames,
            .snapsToFrames = values.snapToFrames,
            .snapsToSections = values.snapToSections,
            .snapsToSegments = values.snapToSegments,
            .snapsToEvents = values.snapToEvents,
            .showsCurveKeys = values.showCurveKeys,
            .timing = {.showsSections = values.showTimingSections,
                       .showsEvents = values.showTimingEvents,
                       .showsEventEnds = values.showTimingEventEnds,
                       .showsImmediateEvents = values.showTimingImmediateEvents,
                       .showsInTracks = values.showTimingInTracks}};
}

Result<void> AnimationTimelinePreferences::SetDisplay(ui::TimeDisplay display) noexcept {
    // 타임코드는 이 화면에서 고를 수 없다.
    if (display == ui::TimeDisplay::Timecode) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool isSeconds = display == ui::TimeDisplay::Seconds;
    const auto format =
        isSeconds ? AnimationTimelineTimeFormat::Seconds : AnimationTimelineTimeFormat::Frames;
    if (Values().timeFormat == format) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.timeFormat = format;
        return Result<void>::Success();
    }

    return writer_.Write(animation_timeline_preferences::TimeFormatTarget,
                         isSeconds ? StringView("Seconds") : StringView("Frames"));
}

Result<void> AnimationTimelinePreferences::SetFlag(bool AnimationTimelineUserSettings::* field,
                                                   StringView target, bool value) noexcept {
    if (Values().*field == value) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.*field = value;
        return Result<void>::Success();
    }

    return writer_.Write(target, value ? StringView("true") : StringView("false"));
}

Result<void> AnimationTimelinePreferences::SetSnapsToFrames(bool snaps) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::snapToFrames,
                   animation_timeline_preferences::SnapToFramesTarget, snaps);
}

Result<void> AnimationTimelinePreferences::SetSnapsToSections(bool snaps) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::snapToSections,
                   animation_timeline_preferences::SnapToSectionsTarget, snaps);
}

Result<void> AnimationTimelinePreferences::SetSnapsToSegments(bool snaps) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::snapToSegments,
                   animation_timeline_preferences::SnapToSegmentsTarget, snaps);
}

Result<void> AnimationTimelinePreferences::SetSnapsToEvents(bool snaps) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::snapToEvents,
                   animation_timeline_preferences::SnapToEventsTarget, snaps);
}

Result<void> AnimationTimelinePreferences::SetShowsCurveKeys(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showCurveKeys,
                   animation_timeline_preferences::ShowCurveKeysTarget, shows);
}

Result<void> AnimationTimelinePreferences::SetShowsTimingSections(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showTimingSections,
                   animation_timeline_preferences::ShowTimingSectionsTarget, shows);
}

Result<void> AnimationTimelinePreferences::SetShowsTimingEvents(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showTimingEvents,
                   animation_timeline_preferences::ShowTimingEventsTarget, shows);
}

Result<void> AnimationTimelinePreferences::SetShowsTimingEventEnds(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showTimingEventEnds,
                   animation_timeline_preferences::ShowTimingEventEndsTarget, shows);
}

Result<void> AnimationTimelinePreferences::SetShowsTimingImmediateEvents(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showTimingImmediateEvents,
                   animation_timeline_preferences::ShowTimingImmediateEventsTarget, shows);
}

Result<void> AnimationTimelinePreferences::SetShowsTimingInTracks(bool shows) noexcept {
    return SetFlag(&AnimationTimelineUserSettings::showTimingInTracks,
                   animation_timeline_preferences::ShowTimingInTracksTarget, shows);
}

Result<void> AnimationTimelinePreferences::Attach(config::ConfigContext& config,
                                                  platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<AnimationTimelineUserSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const AnimationTimelineUserSettings*>(value.Value());
    return Result<void>::Success();
}

void AnimationTimelinePreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
