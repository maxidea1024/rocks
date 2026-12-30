#pragma once

#include "../Modes/LevelEditCommands.h"
#include "LevelDeletion.h"

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class EditorModeManager;
class LevelViewportTracker;
class MenuFillContext;
class MenuOwnerToken;
class MenuRegistry;

// 주 메뉴 Edit의 "Edit" 묶음 이름이다(UE EditMain).
inline constexpr StringView LevelEditMenuSection = "EditMain";

// 주 메뉴 Edit의 History 다음 묶음이다(Docs/Design/RocksStrata/61-DuplicateCommand.ko.md 61.5절 —
// UE FLevelEditorMenu의 EditMain). Duplicate와 Delete가 레벨에서 고른 것에 대한 명령이고, 레벨
// viewport와 같이 편집 모드에 먼저 묻는다. 메뉴를 채울 때 문맥의 레벨과 창을 잡는다. 문맥에 레벨
// 세션이나 창이 없으면 묶음이 비어 있다. 모듈 수명 객체가 쥐고 메뉴 소유자보다 오래 산다. 게임
// 스레드 전용이다.
//
// 사용 예(모듈):
//   LevelEditMenu editMenu_{allocator_};
//   auto added = editMenu_.Register(shell.Menus(), owner, {.commands = &shell.Commands(),
//                                                          .modes = &modes, .tracker = &tracker});
//   ...
//   owner.Reset();
//   editMenu_.Stop();
class LevelEditMenu final {
public:
    struct Args {
        // 글과 단축키를 읽는 등록부다. 비우면 안 된다(계약).
        EditorCommands* commands = nullptr;
        // null이면 모드에 묻지 않는다.
        EditorModeManager* modes = nullptr;
        // null이면 gizmo를 끄는지 보지 않고, 사본을 세 축 모두로 옮긴다.
        const LevelViewportTracker* tracker = nullptr;
    };

    explicit LevelEditMenu(Allocator& allocator) noexcept;

    LevelEditMenu(const LevelEditMenu&) = delete;
    LevelEditMenu& operator=(const LevelEditMenu&) = delete;

    // owner로 묶음을 더한다(소유자를 놓으면 빠진다). args가 가리키는 것은 Stop까지 산다. 오류:
    // 등록부의 것, 할당 실패.
    Result<void> Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                          const Args& args) noexcept;
    // 묻고 있는 창을 닫고 셸의 것을 놓는다. 메뉴 소유자를 놓은 뒤에 부른다.
    void Stop() noexcept;

private:
    Result<void> Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept;
    Result<void> AddItem(ui::MenuBuilder& menu, Guid id, EditorModeEdit edit) noexcept;

    Allocator& allocator_;
    Args args_;
    // 마지막으로 채운 메뉴의 문맥이다. 항목이 이것을 쓴다.
    LevelEditorMenuContext context_;
    LevelEditCommands edits_;
    UniquePtr<LevelDeletion> deletion_;
    bool missingCommandWarned_ = false;
};

} // namespace rocks::editor
