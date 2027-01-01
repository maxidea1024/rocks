#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <Inspector/InspectorAssetContext.h>

namespace rocks {

namespace editor {

class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorViewState;

} // namespace editor

// 타입의 세부 정보가 쓰는 셸의 것이다. editors가 null이면 세부 정보가 없다. 모두 패널보다 오래
// 산다.
struct FoliageDetailsServices {
    const editor::InspectorValueEditors* editors = nullptr;
    // 필드 안 struct처럼 식생이 정하지 않은 것의 배치다. null일 수 있다.
    const editor::InspectorClassLayouts* layouts = nullptr;
    editor::EditorNotifications* notifications = nullptr;
    editor::InspectorAssetContext assets{};
    // 행의 펼침이다. 모드를 껐다 켜도 남게 모드가 쥔다. null일 수 있다.
    SharedPtr<editor::InspectorViewState> state{};

    // Inspector 모듈을 찾아 채운다. 없으면 Error를 남기고 세부 정보를 비운다.
    static FoliageDetailsServices Of(const editor::PanelContext& context,
                                     SharedPtr<editor::InspectorViewState> state) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
