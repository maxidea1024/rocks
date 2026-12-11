#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 설정 화면 컨테이너다(Docs/Design/RocksStrata 31장 STD128 — UE Editor·Project 두 탭). branch
// `Editor`의 설정 struct는 EditorPreferences(사용자 층), 그 밖은 ProjectSettings(프로젝트 층)다.
enum class SettingsContainer : uint8 {
    EditorPreferences,
    ProjectSettings
};

} // namespace rocks::editor
