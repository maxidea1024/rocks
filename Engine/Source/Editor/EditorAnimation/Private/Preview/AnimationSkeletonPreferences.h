#pragma once

#include "../EditorAnimationLog.h"

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <SkeletonView/BoneDrawMode.h>
#include <SkeletonView/LocalAxesMode.h>
#include <SkeletonView/SkeletonViewFlag.h>
#include <SkeletonView/SkeletonViewSettings.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 애니메이션 창들이 스켈레톤 보기의 사용자 설정을 읽고 쓰는 곳이다(Docs/Design/AnimationGraph
// 23.8.1절). 메시 편집기와 같은 설정이다. 모듈이 하나를 쥐고 열린 창이 모두 나눠 쓴다. 설정 문맥이
// 붙으면(Attach) 바꾼 값을 사용자 층에 저장하고, 붙지 않았으면 자기 값만 바꾼다(시험). UI 스레드
// 전용이다.
//
// 사용 예:
//   (void)preferences.Attach(*context, platform::PhysicalFileSystem());   // 창을 만들 때
//   (void)preferences.SetBoneDrawMode(BoneDrawMode::All);
//   preferences.Detach();                                                 // 모듈을 내릴 때
class AnimationSkeletonPreferences final {
public:
    AnimationSkeletonPreferences() noexcept = default;

    AnimationSkeletonPreferences(const AnimationSkeletonPreferences&) = delete;
    AnimationSkeletonPreferences& operator=(const AnimationSkeletonPreferences&) = delete;

    // 지금 값이다. Editor Preferences와 메시 편집기에서 바꾼 것도 보인다. 화면이 프레임마다 읽는다.
    const SkeletonViewSettings& Options() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 값 하나를 바꾼다(같으면 무동작). 사용자 층 폴더가 없으면 메모리의 값만 바꾸고 성공이다.
    // 오류(Error 로그를 남긴다): 층 입력, Sync, 저장의 오류.
    Result<void> SetBoneDrawMode(BoneDrawMode mode) noexcept;
    Result<void> SetLocalAxesMode(LocalAxesMode mode) noexcept;
    Result<void> SetFlag(SkeletonViewFlag flag, bool isSet) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 문맥은 Detach까지 산다. 오류: 다른 문맥이 붙어 있음
    // InvalidArgument, 문맥에 SkeletonViewSettings가 없음 NotFound(Warning).
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    template <class Value>
    Result<void> Set(Value SkeletonViewSettings::* field, Value value, StringView target,
                     StringView text) noexcept;

    SkeletonViewSettings own_{};
    UserSettingsWriter writer_{LogEditorAnimation, "skeleton view"};
    const SkeletonViewSettings* attached_ = nullptr;
};

} // namespace rocks::editor
