#include "ShellCommandSets.h"

#include <EditorFramework/Commands/GenericCommandIds.h>

#include <Localization/Loc.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

namespace {

// 단축키 표 범주다(UE 문맥 표시 이름 — "Common Commands"·"Main Frame").
constexpr TextLiteral GenericCommandCategory =
    Loc("Shell.Commands.CommonCategory", "Common Commands");
constexpr TextLiteral MainFrameCommandCategory =
    Loc("Shell.Commands.MainFrameCategory", "Main Frame");
constexpr TextLiteral AssetEditorCommandCategory =
    Loc("Shell.Commands.AssetEditorCategory", "Asset Editor");
constexpr TextLiteral PlayWorldCommandCategory =
    Loc("Shell.Commands.PlayWorldCategory", "Play World");
constexpr TextLiteral SparksCommandCategory = Loc("Shell.Commands.SparksCategory", "Sparks");

} // namespace

ShellCommandSets::ShellCommandSets(Allocator& allocator) noexcept
    : generic_(allocator), mainFrame_(allocator), assetEditor_(allocator), playWorld_(allocator),
      sparks_(allocator) {
}

Result<void> ShellCommandSets::Register(EditorCommands& commands) noexcept {
    if (genericToken_.IsActive() || mainFrameToken_.IsActive() || assetEditorToken_.IsActive() ||
        playWorldToken_.IsActive() || sparksToken_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    // 정의는 한 번 만든다(Reset 뒤 다시 등록하면 같은 정의를 올린다). 기본 단축키는 UE
    // GenericCommands.cpp 11–25행·MainFrameActions와 같다.
    Result<void> added = Result<void>::Success();
    if (!defined_) {
        added = generic_.Add(GenericUndoCommand, ui::CommonText::Undo,
                             Loc("Shell.Commands.UndoToolTip", "Undoes the last action"),
                             {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}},
                             GenericCommandCategory);
        if (added) {
            added =
                generic_.Add(GenericRedoCommand, ui::CommonText::Redo,
                             Loc("Shell.Commands.RedoToolTip", "Redoes the last undone action"),
                             {.primary = {.key = input::Key::Y, .control = true},
                              .secondary = {.key = input::Key::Z, .shift = true, .control = true}},
                             GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(
                GenericRenameCommand, ui::CommonText::Rename,
                Loc("Shell.Commands.RenameToolTip", "Renames the current selection"),
                {.primary = {.key = input::Key::F2}, .secondary = {}}, GenericCommandCategory);
        }

        if (added) {
            added =
                generic_.Add(GenericDeleteCommand, ui::CommonText::Delete,
                             Loc("Shell.Commands.DeleteToolTip", "Deletes the current selection"),
                             {.primary = {.key = input::Key::Delete},
                              .secondary = {.key = input::Key::Backspace}},
                             GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(
                GenericDuplicateCommand, ui::CommonText::Duplicate,
                Loc("Shell.Commands.DuplicateToolTip", "Duplicates the current selection"),
                {.primary = {.key = input::Key::D, .control = true}, .secondary = {}},
                GenericCommandCategory);
        }

        if (added) {
            added =
                generic_.Add(GenericCutCommand, ui::CommonText::Cut,
                             Loc("Shell.Commands.CutToolTip", "Cuts the current selection"),
                             {.primary = {.key = input::Key::X, .control = true}, .secondary = {}},
                             GenericCommandCategory);
        }

        if (added) {
            added =
                generic_.Add(GenericCopyCommand, ui::CommonText::Copy,
                             Loc("Shell.Commands.CopyToolTip", "Copies the current selection"),
                             {.primary = {.key = input::Key::C, .control = true}, .secondary = {}},
                             GenericCommandCategory);
        }

        if (added) {
            added =
                generic_.Add(GenericPasteCommand, ui::CommonText::Paste,
                             Loc("Shell.Commands.PasteToolTip", "Pastes the clipboard contents"),
                             {.primary = {.key = input::Key::V, .control = true}, .secondary = {}},
                             GenericCommandCategory);
        }

        if (added) {
            added = generic_.Add(
                GenericSelectAllCommand, ui::CommonText::SelectAll,
                Loc("Shell.Commands.SelectAllToolTip", "Selects everything in the current scope"),
                {.primary = {.key = input::Key::A, .control = true}, .secondary = {}},
                GenericCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameSaveLevelCommand, Loc("Shell.Commands.SaveLevel", "Save Current Level"),
                Loc("Shell.Commands.SaveLevelToolTip", "Saves the open level"),
                {.primary = SaveLevelChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameSaveAllCommand, Loc("Shell.Commands.SaveAll", "Save All"),
                Loc("Shell.Commands.SaveAllToolTip", "Saves all unsaved levels and assets to disk"),
                {.primary = SaveAllChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameChooseFilesToSaveCommand,
                Loc("Shell.Commands.ChooseFilesToSave", "Choose Files to Save..."),
                Loc("Shell.Commands.ChooseFilesToSaveToolTip",
                    "Opens a dialog with save options for content and levels"),
                {.primary = ChooseFilesToSaveChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameNewLevelCommand, Loc("Shell.Commands.NewLevel", "New Level..."),
                Loc("Shell.Commands.NewLevelToolTip", "Create a new level."),
                {.primary = NewLevelChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameOpenLevelCommand, Loc("Shell.Commands.OpenLevel", "Open Level..."),
                Loc("Shell.Commands.OpenLevelToolTip", "Loads an existing level"),
                {.primary = OpenLevelChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(MainFrameKeyboardShortcutsCommand,
                                   Loc("Shell.Commands.KeyboardShortcuts", "Keyboard Shortcuts..."),
                                   Loc("Shell.Commands.KeyboardShortcutsToolTip",
                                       "Configure the keyboard shortcuts of this editor"),
                                   {.primary = KeyboardShortcutsChord, .secondary = {}},
                                   MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameToggleFullscreenCommand,
                Loc("Shell.Commands.ToggleFullscreen", "Enable Fullscreen"),
                Loc("Shell.Commands.ToggleFullscreenToolTip",
                    "Enables fullscreen mode for the application, expanding across the entire "
                    "monitor"),
                {.primary = ToggleFullscreenChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameOpenElementTreeCommand,
                Loc("Shell.Commands.OpenElementTree", "Open Element Tree"),
                Loc("Shell.Commands.OpenElementTreeToolTip", "Opens the Element Tree"),
                {.primary = OpenElementTreeChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(MainFrameContentDrawerCommand,
                                   Loc("Shell.Commands.ContentDrawer", "Open Content Drawer"),
                                   Loc("Shell.Commands.ContentDrawerToolTip",
                                       "Opens or closes the Content Drawer above the status bar"),
                                   {.primary = ContentDrawerChord, .secondary = {}},
                                   MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameOutputLogDrawerCommand,
                Loc("Shell.Commands.OutputLogDrawer", "Open Output Log Drawer"),
                Loc("Shell.Commands.OutputLogDrawerToolTip",
                    "Opens or closes the Output Log drawer above the status bar"),
                {.primary = OutputLogDrawerChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameConsoleCommand, Loc("Shell.Commands.Console", "Open Console Command Box"),
                Loc("Shell.Commands.ConsoleToolTip",
                    "Moves the keyboard to the console command box in the status bar, then opens "
                    "the Output Log drawer, then closes it"),
                {.primary = ConsoleChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameSidePanelCommand, Loc("Shell.Commands.SidePanel", "Toggle Side Panel"),
                Loc("Shell.Commands.SidePanelToolTip",
                    "Opens or closes the panel at the right side of this window"),
                {.primary = SidePanelChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = mainFrame_.Add(
                MainFrameExplainCommand, Loc("Shell.Commands.Explain", "Explain This"),
                Loc("Shell.Commands.ExplainToolTip",
                    "Asks the Assistant about the item under the mouse cursor"),
                {.primary = ExplainChord, .secondary = {}}, MainFrameCommandCategory);
        }

        if (added) {
            added = assetEditor_.Add(AssetEditorSaveCommand, ui::CommonText::Save,
                                     Loc("Shell.Commands.SaveAssetToolTip", "Saves this asset"),
                                     {.primary = SaveAssetChord, .secondary = {}},
                                     AssetEditorCommandCategory);
        }

        // Browse to Asset이다(26.5절 7 — UE GlobalEditorCommonCommands.cpp 56행).
        if (added) {
            added = assetEditor_.Add(
                AssetEditorFindInAssetBrowserCommand,
                Loc("Strata.AssetEditor.FindInAssetBrowser", "Browse to Asset"),
                Loc("Strata.AssetEditor.FindInAssetBrowserToolTip",
                    "Browses and selects the asset in the Asset Browser"),
                {.primary = FindInAssetBrowserChord, .secondary = {}}, AssetEditorCommandCategory);
        }

        if (added) {
            added = assetEditor_.Add(
                AssetEditorCloseCommand, Loc("Strata.AssetEditor.Close", "Close Asset Editor"),
                Loc("Strata.AssetEditor.CloseToolTip", "Closes this asset editor window"),
                {.primary = CloseAssetChord, .secondary = {}}, AssetEditorCommandCategory);
        }

        // Tryout Play·Stop이다(35.13절 1 — UE DebuggerCommands.cpp FPlayWorldCommands). Pause
        // 묶음은 아래다(35.14절 2).
        if (added) {
            added = playWorld_.Add(
                PlayWorldPlayCommand, Loc("Shell.Commands.Play", "Play"),
                Loc("Shell.Commands.PlayToolTip", "Plays the open level in the editor"),
                {.primary = PlayWorldPlayChord, .secondary = {}}, PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(PlayWorldStopCommand, Loc("Shell.Commands.Stop", "Stop"),
                                   Loc("Shell.Commands.StopToolTip", "Stops the Tryout session"),
                                   {.primary = PlayWorldStopChord, .secondary = {}},
                                   PlayWorldCommandCategory);
        }

        // Pause·Resume·Skip이다(35.14절 2 — UE DebuggerCommands.cpp 359–364행).
        if (added) {
            added = playWorld_.Add(
                PlayWorldTogglePauseCommand, Loc("Shell.Commands.TogglePause", "Toggle Play/Pause"),
                Loc("Shell.Commands.TogglePauseToolTip",
                    "Resume playing if paused, or pause if playing"),
                {.primary = PlayWorldTogglePauseChord, .secondary = {}}, PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(PlayWorldPauseCommand, Loc("Shell.Commands.Pause", "Pause"),
                                   Loc("Shell.Commands.PauseToolTip", "Pauses the Tryout session"),
                                   {}, PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(
                PlayWorldResumeCommand, Loc("Shell.Commands.Resume", "Resume"),
                Loc("Shell.Commands.ResumeToolTip", "Resumes the paused Tryout session"), {},
                PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(PlayWorldSkipCommand, Loc("Shell.Commands.Skip", "Skip"),
                                   Loc("Shell.Commands.SkipToolTip", "Advances a single frame"), {},
                                   PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(
                PlayWorldMouseControlCommand, Loc("Shell.Commands.MouseControl", "Mouse Control"),
                Loc("Shell.Commands.MouseControlToolTip",
                    "Gives the mouse and keyboard back to the editor while Tryout runs"),
                {.primary = PlayWorldMouseControlChord, .secondary = {}}, PlayWorldCommandCategory);
        }

        // 조종 놓기와 잡기다(54.5절 — UE DebuggerCommands.cpp 365행).
        if (added) {
            added = playWorld_.Add(PlayWorldPossessEjectCommand,
                                   Loc("Shell.Commands.PossessEject", "Possess or Eject Player"),
                                   Loc("Shell.Commands.PossessEjectToolTip",
                                       "Possesses or ejects the player from the camera"),
                                   {.primary = PlayWorldPossessEjectChord, .secondary = {}},
                                   PlayWorldCommandCategory);
        }

        // 조종을 놓은 화면으로 시작한다(54.6절 — UE DebuggerCommands.cpp 347행).
        if (added) {
            added = playWorld_.Add(
                PlayWorldSimulateCommand, Loc("Shell.Commands.Simulate", "Simulate"),
                Loc("Shell.Commands.SimulateToolTip",
                    "Simulate this level in the active level editor viewport"),
                {.primary = PlayWorldSimulateChord, .secondary = {}}, PlayWorldCommandCategory);
        }

        // Play 방식이다(53.5c절 — UE DebuggerCommands.cpp 338–340행).
        if (added) {
            added = playWorld_.Add(PlayWorldPlayInViewportCommand,
                                   Loc("Shell.Commands.PlayInViewport", "Selected Viewport"),
                                   Loc("Shell.Commands.PlayInViewportToolTip",
                                       "Play this level in the active level editor viewport"),
                                   {}, PlayWorldCommandCategory);
        }

        if (added) {
            added = playWorld_.Add(
                PlayWorldPlayInNewWindowCommand,
                Loc("Shell.Commands.PlayInNewWindow", "New Editor Window"),
                Loc("Shell.Commands.PlayInNewWindowToolTip", "Play this level in a new window"), {},
                PlayWorldCommandCategory);
        }

        // Compile Sparks Scripts다(ScriptRuntime 32.121절 c2-D4 — UE Live Coding Ctrl+Alt+F11).
        if (added) {
            added = sparks_.Add(
                SparksCompileScriptsCommand,
                Loc("Shell.Commands.CompileSparksScripts", "Compile Sparks Scripts"),
                Loc("Shell.Commands.CompileSparksScriptsToolTip",
                    "Compiles the project's Sparks scripts now"),
                {.primary = SparksCompileScriptsChord, .secondary = {}}, SparksCommandCategory);
        }

        if (!added) {
            return added;
        }

        defined_ = true;
    }

    auto generic = commands.RegisterSet(GenericCommandSetName, generic_);
    if (!generic) {
        return Result<void>::Failure(generic.Error());
    }

    auto mainFrame = commands.RegisterSet(MainFrameCommandSetName, mainFrame_);
    if (!mainFrame) {
        return Result<void>::Failure(mainFrame.Error());
    }

    auto assetEditor = commands.RegisterSet(AssetEditorCommandSetName, assetEditor_);
    if (!assetEditor) {
        return Result<void>::Failure(assetEditor.Error());
    }

    auto playWorld = commands.RegisterSet(PlayWorldCommandSetName, playWorld_);
    if (!playWorld) {
        return Result<void>::Failure(playWorld.Error());
    }

    auto sparks = commands.RegisterSet(SparksCommandSetName, sparks_);
    if (!sparks) {
        return Result<void>::Failure(sparks.Error());
    }

    genericToken_ = Move(generic.Value());
    mainFrameToken_ = Move(mainFrame.Value());
    assetEditorToken_ = Move(assetEditor.Value());
    playWorldToken_ = Move(playWorld.Value());
    sparksToken_ = Move(sparks.Value());
    return Result<void>::Success();
}

void ShellCommandSets::Reset() noexcept {
    sparksToken_.Reset();
    playWorldToken_.Reset();
    assetEditorToken_.Reset();
    mainFrameToken_.Reset();
    genericToken_.Reset();
}

} // namespace rocks::editor
