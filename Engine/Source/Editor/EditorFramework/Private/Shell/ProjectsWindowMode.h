#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 프로젝트 창의 모드다(Docs/Design/RocksStrata 43.4.3절 1 STD388 — UE CreateProjectBrowserWindow의
// 열기·만들기).
enum class ProjectsWindowMode : uint8 {
    // "Open Project" — 최근 목록에서 고르거나 파일을 찾는다.
    OpenProject,
    // "New Project" — 템플릿으로 새로 만든다.
    NewProject,
};

} // namespace rocks::editor
