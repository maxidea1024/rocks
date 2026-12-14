#pragma once

#include "LevelSelection.h"

#include <Base/Guid.h>
#include <Core/Result.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <Localization/Text.h>

namespace rocks::ui {
class MenuBuilder;
} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class MenuFillContext;
class MenuOwnerToken;
class MenuRegistry;

// 주 메뉴 Select다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 18 — UE
// FLevelEditorMenu::RegisterSelectMenu). 메뉴 `LevelEditor.MainMenu.Select`를 등록해 셸 주 메뉴
// 막대의 Help 앞에 달고, 한 동적 묶음이 채우기 문맥의 LevelEditorMenuContext로 Select All·Unselect
// All·Invert Selection·Hierarchy(Select Immediate Children·Select All Descendants)·구분선·All of
// Same Class를 채운다. 글·설명·단축키는 명령 셋(Strata.Generic·LevelEditor)에서 읽는다(재지정을
// 따른다). 모듈 수명 객체가 쥐고 메뉴 소유자보다 오래 산다. 게임 스레드 전용이다.
class LevelSelectMenu final {
public:
    explicit LevelSelectMenu(Allocator& allocator) noexcept;

    LevelSelectMenu(const LevelSelectMenu&) = delete;
    LevelSelectMenu& operator=(const LevelSelectMenu&) = delete;

    // owner로 메뉴와 막대 항목·묶음을 등록한다(소유자를 놓으면 빠진다). commands는 이 객체가
    // 쓰이는 동안 산다. 오류는 등록부의 것이다.
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                          EditorCommands& commands) noexcept;

    // 열린 레벨이 있고 kind가 요구하면 고른 Actor가 있을 때 참이다(Tryout 중에도 — 36.3절 18).
    static bool CanSelect(const LevelEditorMenuContext& context, LevelSelectionKind kind) noexcept;
    // context의 레벨에 kind 선택을 적용한다(LevelSelection::Apply). 열린 레벨이 없으면
    // Rejected·UnknownDocument다.
    static CommandResult Select(Allocator& allocator, const LevelEditorMenuContext& context,
                                LevelSelectionKind kind) noexcept;

private:
    Result<void> Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    Result<void> FillHierarchy(ui::MenuBuilder& menu,
                               const LevelEditorMenuContext& context) noexcept;
    // setName 셋의 id 명령으로 항목을 단다(label이 비면 명령 글). 셋·명령이 없으면 항목을 빼고
    // 성공이다(Warning은 이 객체 수명 동안 한 번 — 메뉴를 열 때마다 되풀이하지 않는다).
    Result<void> AddItem(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                         StringView setName, Guid id, const Text& label,
                         LevelSelectionKind kind) noexcept;
    // 메뉴 항목 동작이다(실패는 Warning).
    void SelectFromMenu(const LevelEditorMenuContext& context, LevelSelectionKind kind) noexcept;

    Allocator& allocator_;
    EditorCommands* commands_ = nullptr;
    bool missingCommandWarned_ = false;
};

} // namespace rocks::editor
