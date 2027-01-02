#pragma once

#include <EditorFramework/Commands/EditorCommands.h>

namespace rocks::editor {

// 셸이 등록하는 명령 셋 수다(self-test — 패널 모듈은 셋을 더하지 않는다, STD91).
inline constexpr usize ShellCommandSetCount = 5;
// Save Current Level 기본 단축키다(UE FMainFrameCommands::SaveCurrent와 같은 Ctrl+S).
inline constexpr ui::KeyChord SaveLevelChord{.key = input::Key::S, .control = true};
// Save All·Choose Files to Save...다(UE FMainFrameCommands).
inline constexpr ui::KeyChord SaveAllChord{.key = input::Key::S, .shift = true, .control = true};
inline constexpr ui::KeyChord ChooseFilesToSaveChord{
    .key = input::Key::S, .shift = true, .control = true, .alt = true};
// Open Level 기본 단축키다(UE FGlobalEditorCommonCommands::OpenLevel과 같은 Ctrl+O).
inline constexpr ui::KeyChord OpenLevelChord{.key = input::Key::O, .control = true};
// New Level 단축키다(UE FLevelEditorCommands::NewLevel Ctrl+N — 38장 세부 4).
inline constexpr ui::KeyChord NewLevelChord{.key = input::Key::N, .control = true};
// 에셋 창 Save 기본 단축키다(UE FAssetEditorCommonCommands::SaveAsset과 같은 Ctrl+S — MainFrame과
// 관계없는 셋이라 충돌하지 않는다).
inline constexpr ui::KeyChord SaveAssetChord{.key = input::Key::S, .control = true};
// 에셋 창 Browse to Asset 기본 단축키다(UE FGlobalEditorCommonCommands::FindInContentBrowser와 같은
// Ctrl+B — 26장 26.5절 7).
inline constexpr ui::KeyChord FindInAssetBrowserChord{.key = input::Key::B, .control = true};
// 에셋 창 닫기 기본 단축키다(UE FTabCommands::CloseMajorTab과 같은 Ctrl+W).
inline constexpr ui::KeyChord CloseAssetChord{.key = input::Key::W, .control = true};
// Open Element Tree 기본 단축키다(UE FMainFrameCommands::OpenWidgetReflector와 같은 Ctrl+Shift+W).
inline constexpr ui::KeyChord ToggleFullscreenChord{.key = input::Key::F11, .shift = true};
inline constexpr ui::KeyChord KeyboardShortcutsChord{
    .key = input::Key::K, .control = true, .alt = true};
inline constexpr ui::KeyChord OpenElementTreeChord{
    .key = input::Key::W, .shift = true, .control = true};
// 서랍 기본 단축키다(UE OpenContentBrowserDrawer Ctrl+Space·OpenOutputLogDrawer Alt+~).
inline constexpr ui::KeyChord ContentDrawerChord{.key = input::Key::Space, .control = true};
inline constexpr ui::KeyChord OutputLogDrawerChord{.key = input::Key::Grave, .alt = true};
// 콘솔 입력이다(UE OpenConsoleCommandBox — `~`).
inline constexpr ui::KeyChord ConsoleChord{.key = input::Key::Grave};
// 옆 칸을 여닫는 키와 커서 밑의 것을 묻는 키다(RocksStrata 20.13절 8).
inline constexpr ui::KeyChord SidePanelChord{.key = input::Key::F1, .alt = true};
inline constexpr ui::KeyChord ExplainChord{.key = input::Key::F1};
// Tryout Play·Stop 기본 단축키다(UE FPlayWorldCommands RepeatLastPlay Alt+P·StopPlaySession Esc).
inline constexpr ui::KeyChord PlayWorldPlayChord{.key = input::Key::P, .alt = true};
inline constexpr ui::KeyChord PlayWorldStopChord{.key = input::Key::Escape};
// Toggle Play/Pause 기본 단축키다(UE TogglePlayPauseOfPlaySession — Pause 키).
inline constexpr ui::KeyChord PlayWorldTogglePauseChord{.key = input::Key::Pause};
// 게임 화면에서 마우스를 돌려받는 단축키다(UE GetMouseControl Shift+F1).
inline constexpr ui::KeyChord PlayWorldMouseControlChord{.key = input::Key::F1, .shift = true};
// 조종을 놓거나 다시 잡는다(UE PossessEjectPlayer).
inline constexpr ui::KeyChord PlayWorldPossessEjectChord{.key = input::Key::F8};
// 조종을 놓은 화면으로 시작한다(UE Simulate).
inline constexpr ui::KeyChord PlayWorldSimulateChord{.key = input::Key::S, .alt = true};
// Compile Sparks Scripts 기본 단축키다(UE Live Coding Ctrl+Alt+F11 — ScriptRuntime 32.112절 f4-D7).
inline constexpr ui::KeyChord SparksCompileScriptsChord{
    .key = input::Key::F11, .control = true, .alt = true};

// 셸 명령 셋 다섯이다(Docs/Design/RocksStrata 26장 STD85·33.10절 8·35.13절 1):
// `Strata.Generic`(Undo·Redo·Rename·Delete·Duplicate — UE FGenericCommands),
// `Strata.MainFrame`(Save Current Level·Open Element Tree·서랍 둘 — UE
// FMainFrameCommands·FStatusBarCommands), `Strata.AssetEditor`(에셋 창 Save — UE
// FAssetEditorCommonCommands), `Strata.PlayWorld`(Tryout Play·Stop·Toggle Play/Pause·
// Pause·Resume·Skip — UE FPlayWorldCommands), `Strata.Sparks`(Compile Sparks Scripts — UE Live
// Coding 자리, ScriptRuntime 32.121절 c2-D4). 셸 모듈 Startup이 정의를 만들고 명령 등록부에
// 올린다(기능 모듈 Startup보다 먼저 — 모듈이 Generic을 부모로 둘 수 있다). 소멸·Reset이 등록을
// 놓는다. 모듈 수명 객체가 쥔다.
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

    const ui::CommandSet& AssetEditor() const noexcept {
        return assetEditor_;
    }

    const ui::CommandSet& PlayWorld() const noexcept {
        return playWorld_;
    }

    const ui::CommandSet& Sparks() const noexcept {
        return sparks_;
    }

private:
    ui::CommandSet generic_;
    ui::CommandSet mainFrame_;
    ui::CommandSet assetEditor_;
    ui::CommandSet playWorld_;
    ui::CommandSet sparks_;
    CommandSetToken genericToken_;
    CommandSetToken mainFrameToken_;
    CommandSetToken assetEditorToken_;
    CommandSetToken playWorldToken_;
    CommandSetToken sparksToken_;
    bool defined_ = false;
};

} // namespace rocks::editor
