#pragma once

#include "../LevelEditorLog.h"

#include <Core/Result.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <LevelEditor/OutlinerUserSettings.h>

namespace rocks::editor {

// Outliner가 쓰는 사용자 설정이다(Docs/Design/RocksStrata 46.6절). 설정 문맥이 붙지 않은 동안(시험·
// 셸 밖)은 자기 값을 쓴다.
//
// 사용 예:
//   (void)preferences.Attach(*context.settings, platform::PhysicalFileSystem());
//   (void)preferences.SetHideEmptyFolders(true);
//
// 스레드: UI 스레드 전용이다.
class OutlinerPreferences final {
public:
    OutlinerPreferences() noexcept = default;

    OutlinerPreferences(const OutlinerPreferences&) = delete;
    OutlinerPreferences& operator=(const OutlinerPreferences&) = delete;

    // 지금 값이다. 참조의 내용은 다음 바꾸기·설정 Sync가 바꾼다.
    const OutlinerUserSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 빈 폴더 감추기를 바꾸고 저장한다(같으면 무동작). 오류(로그에 남는다):
    // UserSettingsWriter::Write의 오류.
    Result<void> SetHideEmptyFolders(bool hide) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 무동작). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config, platform::FileSystem& files) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다.
    void Detach() noexcept;

private:
    OutlinerUserSettings own_{};
    UserSettingsWriter writer_{LogLevelEditor, "Outliner"};
    const OutlinerUserSettings* attached_ = nullptr;
};

} // namespace rocks::editor
