#pragma once

#include <EditorFramework/Commands/EditorCommands.h>

namespace rocks::editor {

// 셸이 등록하는 명령 셋 수다(self-test — 패널 모듈은 셋을 더하지 않는다, STD91).
inline constexpr usize ShellCommandSetCount = 2;
// Save Current Level 기본 단축키다(UE FMainFrameCommands::SaveCurrent와 같은 Ctrl+S).
inline constexpr ui::KeyChord SaveLevelChord{.key = input::Key::S, .control = true};
// Open Element Tree 기본 단축키다(UE FMainFrameCommands::OpenWidgetReflector와 같은 Ctrl+Shift+W).
inline constexpr ui::KeyChord OpenElementTreeChord{
    .key = input::Key::W, .shift = true, .control = true};

// 셸 명령 셋 둘이다(Docs/Design/RocksStrata 26장 STD85): `Strata.Generic`(Undo·Redo·Rename·
// Delete·Duplicate — UE FGenericCommands)과 `Strata.MainFrame`(Save Current Level — UE
// FMainFrameCommands). 셸 모듈 Startup이 정의를 만들고 명령 등록부에 올린다(기능 모듈 Startup보다
// 먼저 — 모듈이 Generic을 부모로 둘 수 있다). 소멸·Reset이 등록을 놓는다. 모듈 수명 객체가 쥔다.
class ShellCommandSets {
public:
    explicit ShellCommandSets(Allocator& allocator) noexcept;

    ShellCommandSets(const ShellCommandSets&) = delete;
    ShellCommandSets& operator=(const ShellCommandSets&) = delete;

    // 정의를 만들고 등록한다. 두 번 부르면 AlreadyExists, 그 밖은 CommandSet·등록부 오류다.
    Result<void> Register(EditorCommands& commands) noexcept;
    // 등록을 놓는다(정의는 남는다).
    void Reset() noexcept;

    const ui::CommandSet& Generic() const noexcept {
        return generic_;
    }

    const ui::CommandSet& MainFrame() const noexcept {
        return mainFrame_;
    }

private:
    ui::CommandSet generic_;
    ui::CommandSet mainFrame_;
    CommandSetToken genericToken_;
    CommandSetToken mainFrameToken_;
    bool defined_ = false;
};

} // namespace rocks::editor
