#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 패널을 여는 항목이 놓이는 막대 메뉴의 자리다(Docs/Design/RocksStrata 20장 STD463 — UE
// FTabSpawnerEntry::SetGroup의 WorkspaceMenuStructure). 같은 자리의 항목은 이름순이다.
enum class PanelMenuPlace : uint8 {
    // Window의 Level Editor 묶음이다.
    LevelEditor,
    // Window의 Level Editor 묶음 안 Inspector 하위 메뉴다(UE Details).
    Inspector,
    // Window의 Log 묶음이다.
    Log,
    // Tools의 Tools 묶음이다.
    Tools,
    // Tools의 Instrumentation 묶음 안 Debug 하위 메뉴다.
    Debug,
    // 메뉴에 보이지 않는다. 다른 메뉴나 동작이 여는 패널에 쓴다(Edit의 설정 창, 에셋의 Reference
    // Viewer).
    Hidden
};

} // namespace rocks::editor
