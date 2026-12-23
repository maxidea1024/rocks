#pragma once

#include <EditorBackend/Lighting/LightingBuildUserSettings.h>

namespace rocks {

class Allocator;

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
//   ShellLightingPreferences preferences(allocator, args.settings,
//   &platform::PhysicalFileSystem()); preferences.SetQuality(LightBakeQuality::High);
//   request.overrides.quality = preferences.Quality();
//
// 수명: settings와 files는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellLightingPreferences {
public:
    // files가 null이면 고른 값을 파일에 저장하지 않는다(사람 없는 실행).
    ShellLightingPreferences(Allocator& allocator, config::ConfigContext* settings,
                             platform::FileSystem* files) noexcept;

    ShellLightingPreferences(const ShellLightingPreferences&) = delete;
    ShellLightingPreferences& operator=(const ShellLightingPreferences&) = delete;

    LightBakeQuality Quality() const noexcept {
        return Values().quality;
    }

    // 품질을 바꾸고 사용자 층에 저장한다. 실패하면 Warning을 남긴다.
    void SetQuality(LightBakeQuality quality) noexcept;

    bool ShowsUnbuiltMessage() const noexcept {
        return Values().showUnbuiltMessage;
    }

private:
    const LightingBuildUserSettings& Values() const noexcept;

    Allocator& allocator_;
    config::ConfigContext* settings_;
    platform::FileSystem* files_;
    LightingBuildUserSettings own_;
};

} // namespace rocks::editor
