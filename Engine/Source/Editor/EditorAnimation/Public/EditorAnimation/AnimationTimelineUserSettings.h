#pragma once

#include <EditorAnimation/AnimationTimelineTimeFormat.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 애니메이션 타임라인의 사용자 설정이다(Docs/Design/AnimationComposition 13.14.5절 — UE
// UPersonaOptions의 타임라인 항목). Editor Preferences의 Animation Timeline 절에 서고, 바꾼 값은
// 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 타임라인의 Options 메뉴도
// 바꾼다. EditorAnimation 모듈이 RegisterSettings로 등록하고 AnimationTimelinePreferences가 읽고
// 쓴다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AnimationTimeline"),
             DisplayName = "Animation Timeline",
             Help = "How the timeline of the animation editors shows and snaps time.")
struct AnimationTimelineUserSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Time", DisplayName = "Time Format",
                   Help = "Shows the time of the timeline in seconds or in frames.")
    AnimationTimelineTimeFormat timeFormat = AnimationTimelineTimeFormat::Frames;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Snapping", DisplayName = "Snap to Frames",
                   Help = "Moves dragged items to whole frames.")
    bool snapToFrames = false;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Snapping", DisplayName = "Snap to Sections",
                   Help = "Moves dragged items to the start of a nearby section.")
    bool snapToSections = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Snapping", DisplayName = "Snap to Segments",
                   Help = "Moves dragged items to the start or the end of a nearby segment.")
    bool snapToSegments = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Snapping", DisplayName = "Snap to Events",
                   Help = "Moves dragged items to a nearby event, or to its end if it has a "
                          "duration.")
    bool snapToEvents = false;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Curves", DisplayName = "Show Curve Keys",
                   Help = "Shows the keys on the curves of the timeline.")
    bool showCurveKeys = false;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Timing", DisplayName = "Show Timing of Sections",
                   Help = "Numbers the sections in the Timing row.")
    bool showTimingSections = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Timing", DisplayName = "Show Timing of Events",
                   Help = "Numbers the events, and the starts of ranged events, in the Timing row.")
    bool showTimingEvents = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Timing",
                   DisplayName = "Show Timing of Ranged Event Ends",
                   Help = "Numbers the ends of ranged events in the Timing row.")
    bool showTimingEventEnds = true;

    ROCKS_PROPERTY(
        Edit, UserConfig, Category = "Timing", DisplayName = "Show Timing of Immediate Events",
        Help = "Numbers the immediate events, and the starts of ranged ones, in the Timing row.")
    bool showTimingImmediateEvents = true;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Timing",
                   DisplayName = "Show Timing Numbers in Tracks",
                   Help = "Shows the timing number in front of the name of a section or an event.")
    bool showTimingInTracks = false;
};

} // namespace rocks::editor
