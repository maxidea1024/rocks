#pragma once

#include <Base/Guid.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <EditorViewport/Modes/EditorModeListener.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class MenuRegistry;
class ShellExtensions;

// 편집 모드를 켜는 명령과 주 툴바의 모드 콤보다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// 51.6절 — UE FLevelEditorModesCommands와 툴바의 Editor Modes 콤보).
//
// - 명령 셋 "LevelEditor.Modes"에 모드마다 명령 하나를 둔다. 기본 단축키는 목록 순서대로
//   Shift+1부터 Shift+9까지다. 모드 목록이 바뀌면 셋을 새로 만든다. 사용자가 고친 단축키는 명령
//   id로 남는다.
// - 주 창 어디서나 듣는다. 떼어 낸 창의 패널은 받지 않은 키를 Process로 준다.
// - 콤보는 켜진 모드의 이름과 아이콘을 보이고, 메뉴에서 모드를 고른다.
//
// 사용 예(LevelEditor 모듈):
//   auto started = modeCommands_.Start({.modes = &modes_.Manager(), .commands = &shell->Commands(),
//                                       .extensions = &shell->Extensions(),
//                                       .menus = &shell->Menus(), .lease = context.Lease()});
//   modeCommands_.Stop();   // Shutdown
//
// 수명: Args가 가리키는 것은 Stop까지 산다. 셸 UI 스레드 전용이다.
class LevelModeCommands final : private EditorModeListener {
public:
    struct Args {
        EditorModeManager* modes = nullptr;
        EditorCommands* commands = nullptr;
        ShellExtensions* extensions = nullptr;
        MenuRegistry* menus = nullptr;
        ModuleLease lease{};
    };

    explicit LevelModeCommands(Allocator& allocator) noexcept;
    ~LevelModeCommands() noexcept;

    LevelModeCommands(const LevelModeCommands&) = delete;
    LevelModeCommands& operator=(const LevelModeCommands&) = delete;

    // 명령과 콤보를 올린다. 두 번 부르면 AlreadyExists, Strata.Generic 셋이 없으면 NotFound,
    // 나머지는 등록과 할당 오류다. 실패하면 아무것도 남기지 않는다.
    Result<void> Start(Args&& args) noexcept;
    // 내린다. 시작하지 않았으면 아무 일도 없다.
    void Stop() noexcept;

    // chord가 모드 명령이면 켜고 참이다. 주 창 밖 패널이 받지 않은 키를 준다.
    bool Process(const ui::KeyChord& chord, bool repeat) const noexcept;

    // 지금 명령 목록이다(시험과 자체 검사 — 시작 전에는 null).
    const ui::CommandList* Commands() const noexcept {
        return table_ ? table_->list.Get() : nullptr;
    }

private:
    // 목록 하나의 명령이다. 열린 메뉴가 함께 쥐므로 목록이 바뀌어도 메뉴가 닫힐 때까지 산다.
    struct Table {
        explicit Table(Allocator& allocator) noexcept : set(allocator) {
        }

        ui::CommandSet set;
        SharedPtr<ui::CommandList> list;
    };

    void OnModesChanged(EditorModeManager& modes) noexcept override;
    void OnActiveModeChanged(EditorModeManager& modes, StringView previous) noexcept override;

    // 지금 모드 목록으로 명령을 새로 만들어 올린다. 실패하면 명령이 없다.
    Result<void> BuildCommands() noexcept;
    void DropCommands() noexcept;
    Result<void> RegisterMenu() noexcept;
    // 콤보의 이름과 아이콘을 켜진 모드로 바꾼다.
    Result<void> UpdateCombo() noexcept;
    Result<void> FillMenu(ui::MenuBuilder& menu) const noexcept;

    bool CanActivate(Guid command) const noexcept;
    void Activate(Guid command) const noexcept;
    bool IsActive(Guid command) const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<Table> table_;
    // 셋을 뗀 뒤 목록을 부수도록 table_ 뒤에 둔다. 창 명령을 셋보다 먼저 놓는다.
    CommandSetToken setToken_;
    ShellExtensionToken windowToken_;
    MenuOwnerToken menuOwner_;
};

} // namespace rocks::editor
