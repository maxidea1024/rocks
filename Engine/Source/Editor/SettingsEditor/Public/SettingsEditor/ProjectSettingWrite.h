#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 설정 화면 밖 프로젝트 설정 필드 쓰기 한 번의 결과다(Docs/Design/RocksStrata 31장 세부 16 —
// SettingsEditorModuleApi::WriteProjectSetting). shadowed는 더 강한 층(명령줄 등)에 가려 config
// 값이 바뀌지 않았다는 뜻이다(파일에는 썼다 — 부르는 쪽이 알린다).
struct ProjectSettingWrite {
    bool shadowed = false;
};

} // namespace rocks::editor
