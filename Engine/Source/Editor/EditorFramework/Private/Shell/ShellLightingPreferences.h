#pragma once

#include <Core/Text/StringView.h>
#include <EditorBackend/Lighting/LightingBuildUserSettings.h>

namespace rocks {

namespace config {

class ConfigContext;

} // namespace config

namespace platform {

class FileSystem;

} // namespace platform

} // namespace rocks

namespace rocks::editor {

// 조명 굽기의 사용자 설정을 읽고 쓴다(Docs/Design/Ignis 14.16.7절). 설정 문맥이 있으면 그 값이고,
// 없으면(시험 셸) 자기 값이다.
//
// 예:
//   ShellLightingPreferences preferences(args.settings, &platform::PhysicalFileSystem());
//   preferences.SetQuality(LightBakeQuality::High);
//   request.overrides.quality = preferences.Quality();
//
// 수명: settings와 files는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellLightingPreferences {
public:
    // files가 null이면 고른 값을 파일에 저장하지 않는다(사람 없는 실행).
    ShellLightingPreferences(config::ConfigContext* settings, platform::FileSystem* files) noexcept;

    ShellLightingPreferences(const ShellLightingPreferences&) = delete;
    ShellLightingPreferences& operator=(const ShellLightingPreferences&) = delete;

    LightBakeQuality Quality() const noexcept {
        return Values().quality;
    }

    // 품질을 바꾸고 사용자 층에 저장한다. 실패하면 Warning을 남긴다.
    void SetQuality(LightBakeQuality quality) noexcept;

    // 굽는 중의 조명을 viewport에 보인다(Docs/Design/Ignis 14.20.8절).
    bool ShowsPreview() const noexcept {
        return Values().showPreview;
    }

    void SetShowsPreview(bool shows) noexcept;

    // 굽는 동안 고치면 고친 장면으로 다시 굽는다(14.20.9절). 미리보기가 꺼져 있으면 쓰이지 않는다.
    bool FollowsEdits() const noexcept {
        return Values().followEdits;
    }

    void SetFollowsEdits(bool follows) noexcept;

    // 미리보기에 진행 막대를 그린다.
    bool ShowsProgressBars() const noexcept {
        return Values().showProgressBars;
    }

    void SetShowsProgressBars(bool shows) noexcept;

    bool ShowsUnbuiltMessage() const noexcept {
        return Values().showUnbuiltMessage;
    }

private:
    const LightingBuildUserSettings& Values() const noexcept;
    // 문맥의 값을 쓰는지다. 아니면 own_을 바로 바꾼다.
    bool UsesContext() const noexcept {
        return &Values() != &own_;
    }

    // 칸 하나만 쓴다. 다른 칸의 사용자 값은 그대로다.
    void Store(StringView target, StringView value) noexcept;

    config::ConfigContext* settings_;
    platform::FileSystem* files_;
    LightingBuildUserSettings own_;
};

} // namespace rocks::editor
