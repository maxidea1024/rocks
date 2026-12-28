#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>

namespace rocks {

namespace editor {

class EditorModeManager;
class MenuRegistry;

} // namespace editor

namespace ui {

class MenuBuilder;

} // namespace ui

// 레벨 viewport의 View Modes 메뉴 끝에 붙는 지형 보기 메뉴다(Docs/Design/Terrain 7.9.7절 — UE
// FLandscapeEditorModule::ConstructLandscapeViewportMenu). 항목은 콘솔 변수
// terrain.debug_view_mode를 바꾼다. 편집 모드 전용 보기는 지형 모드가 켜져 있을 때만 있다.
//
// 사용 예(모듈 Startup):
//   if (auto added = viewMenu_.Register(shell->Menus(), levelEditor->Modes(), context.Lease());
//       !added) {
//       return added;
//   }
class TerrainViewMenu final {
public:
    // 하위 메뉴의 등록 이름이다. 다른 모듈이 항목을 더할 수 있다.
    static constexpr StringView MenuName = "TerrainEditor.Visualizers";

    // 메뉴를 등록한다. modes는 Reset까지 산다. 오류: 메뉴 등록부의 오류(더한 것은 모두 걷힌다).
    Result<void> Register(editor::MenuRegistry& menus, const editor::EditorModeManager& modes,
                          ModuleLease lease) noexcept;
    void Reset() noexcept {
        owner_.Reset();
    }

private:
    static Result<void> Fill(ui::MenuBuilder& menu,
                             const editor::EditorModeManager& modes) noexcept;

    editor::MenuOwnerToken owner_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
