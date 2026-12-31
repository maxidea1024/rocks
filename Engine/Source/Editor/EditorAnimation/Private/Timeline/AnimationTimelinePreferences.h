#pragma once

#include "../EditorAnimationLog.h"
#include "AnimationTimelineOptions.h"

#include <Core/Result.h>
#include <EditorAnimation/AnimationTimelineUserSettings.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 타임라인의 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/AnimationComposition 13.14.5절). 모듈이
// 하나를 쥐고 열린 창이 모두 나눠 쓴다. 설정 문맥이 붙으면(Attach) 바꾼 값을 사용자 층에 저장하고,
// 붙지 않았으면 자기 값만 바꾼다(시험). UI 스레드 전용이다.
//
// 사용 예:
//   (void)preferences.Attach(*context, platform::PhysicalFileSystem());   // 모듈을 올릴 때
//   (void)preferences.SetSnapsToFrames(true);
//   preferences.Detach();                                                 // 모듈을 내릴 때
class AnimationTimelinePreferences final {
public:
    AnimationTimelinePreferences() noexcept = default;

    AnimationTimelinePreferences(const AnimationTimelinePreferences&) = delete;
    AnimationTimelinePreferences& operator=(const AnimationTimelinePreferences&) = delete;

    // 지금 값이다. Editor Preferences에서 바꾼 것도 보인다. 화면이 프레임마다 읽는다.
    AnimationTimelineOptions Options() const noexcept;

    // 값 하나를 바꾼다(같으면 무동작). 사용자 층 폴더가 없으면 메모리의 값만 바꾸고 성공이다.
    // 오류(Error 로그를 남긴다): 층 입력, Sync, 저장의 오류.
    Result<void> SetDisplay(ui::TimeDisplay display) noexcept;
    Result<void> SetSnapsToFrames(bool snaps) noexcept;
    Result<void> SetSnapsToSections(bool snaps) noexcept;
    Result<void> SetSnapsToSegments(bool snaps) noexcept;
    Result<void> SetSnapsToEvents(bool snaps) noexcept;
    Result<void> SetShowsCurveKeys(bool shows) noexcept;
    Result<void> SetShowsTimingSections(bool shows) noexcept;
    Result<void> SetShowsTimingEvents(bool shows) noexcept;
    Result<void> SetShowsTimingEventEnds(bool shows) noexcept;
    Result<void> SetShowsTimingImmediateEvents(bool shows) noexcept;
    Result<void> SetShowsTimingInTracks(bool shows) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach까지 산다. 오류: 다른 문맥이 붙어 있음
    // InvalidArgument, 문맥에 AnimationTimelineUserSettings가 없음 NotFound(Warning).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    const AnimationTimelineUserSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    Result<void> SetFlag(bool AnimationTimelineUserSettings::* field, StringView target,
                         bool value) noexcept;

    AnimationTimelineUserSettings own_{};
    UserSettingsWriter writer_{LogEditorAnimation, "animation timeline"};
    const AnimationTimelineUserSettings* attached_ = nullptr;
};

} // namespace rocks::editor
