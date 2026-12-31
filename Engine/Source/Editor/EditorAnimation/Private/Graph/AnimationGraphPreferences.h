#pragma once

#include "../EditorAnimationLog.h"

#include <Core/Result.h>
#include <EditorAnimation/AnimationGraphUserSettings.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 그래프 창의 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/AnimationGraph 28.3절). 모듈이 하나를
// 쥐고 열린 창이 모두 나눠 쓴다. 설정 문맥이 붙으면(Attach) 바꾼 값을 사용자 층에 저장하고, 붙지
// 않았으면 자기 값만 바꾼다(시험). UI 스레드 전용이다.
//
// 사용 예:
//   (void)preferences.Attach(*context, platform::PhysicalFileSystem());   // 창을 만들 때
//   (void)preferences.SetWatchesSelectedNodes(true);
//   preferences.Detach();                                                 // 모듈을 내릴 때
class AnimationGraphPreferences final {
public:
    AnimationGraphPreferences() noexcept = default;

    AnimationGraphPreferences(const AnimationGraphPreferences&) = delete;
    AnimationGraphPreferences& operator=(const AnimationGraphPreferences&) = delete;

    // 지금 값이다. Editor Preferences에서 바꾼 것도 보인다. 화면이 프레임마다 읽는다.
    bool WatchesSelectedNodes() const noexcept {
        return Values().watchSelectedNodes;
    }

    // 값을 바꾼다(같으면 무동작). 사용자 층 폴더가 없으면 메모리의 값만 바꾸고 성공이다.
    // 오류(Error 로그를 남긴다): 층 입력, Sync, 저장의 오류.
    Result<void> SetWatchesSelectedNodes(bool watches) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach까지 산다. 오류: 다른 문맥이 붙어 있음
    // InvalidArgument, 문맥에 AnimationGraphUserSettings가 없음 NotFound(Warning).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    const AnimationGraphUserSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    AnimationGraphUserSettings own_{};
    UserSettingsWriter writer_{LogEditorAnimation, "animation graph editor"};
    const AnimationGraphUserSettings* attached_ = nullptr;
};

} // namespace rocks::editor
