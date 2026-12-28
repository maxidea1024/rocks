#pragma once

#include "ShellSparksSave.h"

#include <EditorFramework/Menus/MenuOwnerToken.h>

#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/KeyChord.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {
class Application;
class BindingManager;
class CommandList;
class CommandSet;
class Element;
} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;

// Compile Sparks Scripts 단추 아이콘이다(Engine/Content/Editor/Icons/Toolbar/CompileScripts.svg).
inline constexpr ui::VectorImageKey ShellCompileScriptsIcon =
    ui::VectorImageKey::FromPath("Toolbar/CompileScripts");
// 등록하는 항목 이름이다(Tools › Programming과 상태 표시줄 Compile 묶음 — 자리 대상·self-test).
inline constexpr StringView ShellCompileScriptsEntry = "CompileSparksScripts";

// 저장 compile이 꺼진 까닭의 툴팁 글이다(Docs/Design/ScriptRuntime/36-EI6f4.ko.md 32.121절 c2-D4).
// None이면 description(명령 설명 — `Compiles the project's Sparks scripts now`)의 사본이다
// (32.122절 Strata 리뷰 — 같은 글의 Loc 키를 두 번 두지 않는다).
Text SparksCompileToolTip(SparksSaveOffReason reason, const Text& description) noexcept;

// Compile Sparks Scripts 명령이다(32.121절 c2-D4 — UE Live Coding Ctrl+Alt+F11 자리). 명령 셋
// `Strata.Sparks`의 창 단위 명령 목록(Ctrl+Alt+F11)과 메뉴 항목 둘(Tools › Programming 항목,
// 상태 표시줄 도구 막대 `Compile` 묶음의 아이콘 단추)을 쥔다. 실행은
// ShellSparksSave::CompileScripts, 사용 가능은 IsEnabled다. 항목 툴팁은 켜졌으면 명령 설명,
// 꺼졌으면 사유다(동작 항목 — UE SLevelEditor의 Compile 단추가 FUIAction 단추인 것과 같다).
// 켜짐·꺼진 사유·바인딩 chord가 바뀌면 Refresh가 두 항목을 다시 단다(같은 소유자·이름이면
// 바뀐다).
//
// 사용(셸 RunWindows):
//   ShellSparksCommands sparksCommands(allocator, menus, sparksSave);
//   (void)sparksCommands.Initialize(shellCommands.Sparks(), commands.Bindings());
//   (void)sparksCommands.Register();          // 두 메뉴가 아직 없어도 된다(등록부가 자리
//                                             // 메뉴를 만든다 — 주 메뉴·상태 표시줄 등록이
//                                             // 나중에 채운다)
//   ... 주 메뉴 factory: sparksCommands.AttachCommands(app);
//   ... 프레임마다: sparksCommands.Refresh();
//
// 수명: 등록부·저장 compile·명령 셋·바인딩은 이 객체보다 오래 산다. 소유 스레드 전용이다.
class ShellSparksCommands {
public:
    ShellSparksCommands(Allocator& allocator, MenuRegistry& registry,
                        ShellSparksSave& save) noexcept;
    ~ShellSparksCommands() noexcept;

    ShellSparksCommands(const ShellSparksCommands&) = delete;
    ShellSparksCommands& operator=(const ShellSparksCommands&) = delete;

    // 명령 목록을 만든다. 두 번 부르면 AlreadyExists, 셋에 명령이 없으면 NotFound, 나머지는 할당
    // 오류다.
    Result<void> Initialize(const ui::CommandSet& sparks,
                            const ui::BindingManager& bindings) noexcept;

    // 메뉴 항목 둘을 단다(소유자 `EditorFramework.Sparks`). Initialize 전이면 NotReady, 두 번
    // 부르면 AlreadyExists, 나머지는 등록부 오류다(실패하면 더한 것을 모두 뺀다).
    Result<void> Register() noexcept;

    // 프레임 한 번이다: 켜짐·꺼진 사유·chord가 단 때와 다르면 항목을 다시 단다(실패는 Error — 앞
    // 항목이 남는다).
    void Refresh() noexcept;

    // 명령 목록을 주 창의 창 단위 명령으로 붙인다. Initialize 전이면 NotReady, 두 번 부르면
    // AlreadyExists, 나머지는 Application 오류다. 소멸이 뗀다.
    // 단축키는 scope(레벨 탭 내용)가 보일 때만 듣는다(Docs/Design/RocksStrata 43.4.4절 STD394).
    Result<void> AttachCommands(ui::Application& app, const SharedPtr<ui::Element>& scope) noexcept;

    // 창 단위 명령 목록이다(Initialize 전이면 null).
    SharedPtr<const ui::CommandList> CommandList() const noexcept {
        return commands_;
    }

    // 지금 단 항목이 켜짐으로 달렸는지다(시험·self-test).
    bool IsRegisteredEnabled() const noexcept {
        return registeredEnabled_;
    }

private:
    Result<void> AddEntries() noexcept;
    ui::KeyChord CurrentChord() const noexcept;

    Allocator& allocator_;
    MenuRegistry& registry_;
    ShellSparksSave& save_;
    MenuOwnerToken owner_;
    SharedPtr<ui::CommandList> commands_;
    WeakPtr<ui::Application*> app_;
    // 항목을 단 때의 켜짐·꺼진 사유·단축키다(Refresh가 비교한다).
    ui::KeyChord registeredChord_{};
    SparksSaveOffReason registeredReason_ = SparksSaveOffReason::Off;
    bool registeredEnabled_ = false;
};

} // namespace rocks::editor
