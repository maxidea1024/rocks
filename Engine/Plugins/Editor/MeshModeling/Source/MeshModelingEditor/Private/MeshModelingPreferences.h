#pragma once

#include "MeshModelingEditorLog.h"

#include <Core/Result.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>
#include <MeshModelingEditor/MeshModelingUserSettings.h>

namespace rocks::editor {

// 메시 도구가 쓰는 사용자 설정이다(Docs/Design/MeshModeling 4.2절). 모듈이 하나를 갖는다. 설정
// 문맥이 붙지 않은 동안(시험)은 자기 값을 쓴다. 셸 UI 스레드 전용이다.
//
// 사용 예:
//   (void)preferences.Attach(*host.Settings());
//   (void)preferences.SetEditingTools(false);
class MeshModelingPreferences final {
public:
    MeshModelingPreferences() noexcept = default;

    MeshModelingPreferences(const MeshModelingPreferences&) = delete;
    MeshModelingPreferences& operator=(const MeshModelingPreferences&) = delete;

    bool EditingTools() const noexcept {
        return attached_ != nullptr ? attached_->editingTools : own_.editingTools;
    }
    // 값을 바꾸고 저장한다(같으면 아무 일도 없다). 오류(로그에 남는다): UserSettingsWriter::Write의
    // 오류.
    Result<void> SetEditingTools(bool on) noexcept;

    // 설정 문맥을 붙인다(같은 문맥이면 아무 일도 없다). 오류: UserSettingsWriter::Attach와 같다.
    Result<void> Attach(config::ConfigContext& config) noexcept;
    // 문맥을 뗀다. 마지막 값은 자기 값으로 남는다. 문맥이 사라지기 전에 부른다.
    void Detach() noexcept;

private:
    MeshModelingUserSettings own_{};
    UserSettingsWriter writer_{LogMeshModelingEditor, "mesh editing tools"};
    const MeshModelingUserSettings* attached_ = nullptr;
};

} // namespace rocks::editor
