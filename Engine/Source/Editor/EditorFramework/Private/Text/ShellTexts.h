#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Localization/LocalizedTextDesc.h>

namespace rocks::editor {

// 셸 화면 문자열의 자리다(ShellTextTable 순서와 같다).
enum class ShellText : uint8 {
    StatusReady,
    OutputLogName,
    OutputLogUnavailable,
    ToolPartsName,
    ToolPartsHint,
    ToolPartsPageFailed,
    KeyboardShortcutsName,
    MenuFile,
    MenuEdit,
    MenuWindow,
    MenuHelp,
    FileExit,
    FileExitToolTip,
    HelpAbout,
    WindowSaveLayout,
    WindowSaveLayoutToolTip,
    WindowResetLayout,
    WindowResetLayoutToolTip,
    KeyBindingsSaveFailed,
    LayoutSaveFailed,
    ProgressDismiss,
    ProgressCancel,
    ProgressWindowTitle,
    ElementTreeName,
    Count
};

// 셸 문자열의 namespace다(Docs/Design/RocksStrata 16.13절).
inline constexpr StringView ShellTextNamespace = "Strata.Shell";

// 셸 문자열 표다(영어 원문). 제품 이름 "Rocks Strata" 자체(창 제목)는 지역화하지 않는다.
inline constexpr LocalizedTextDesc ShellTextTable[] = {
    {ShellTextNamespace, "Status.Ready", "Ready"},
    {ShellTextNamespace, "Panel.OutputLog.Name", "Output Log"},
    {ShellTextNamespace, "Panel.OutputLog.Unavailable", "Log output is not available in this run."},
    {ShellTextNamespace, "Panel.ToolParts.Name", "Tool Parts"},
    {ShellTextNamespace, "Panel.ToolParts.Hint", "The tool parts gallery will appear here."},
    {ShellTextNamespace, "Panel.ToolParts.PageFailed", "The page could not be built."},
    {ShellTextNamespace, "Panel.KeyboardShortcuts.Name", "Keyboard Shortcuts"},
    {ShellTextNamespace, "Menu.File", "File"},
    {ShellTextNamespace, "Menu.Edit", "Edit"},
    {ShellTextNamespace, "Menu.Window", "Window"},
    {ShellTextNamespace, "Menu.Help", "Help"},
    {ShellTextNamespace, "Menu.File.Exit", "Exit"},
    {ShellTextNamespace, "Menu.File.Exit.ToolTip", "Closes Rocks Strata"},
    {ShellTextNamespace, "Menu.Help.About", "About Rocks Strata"},
    {ShellTextNamespace, "Menu.Window.SaveLayout", "Save Layout"},
    {ShellTextNamespace, "Menu.Window.SaveLayout.ToolTip", "Saves the current panel layout"},
    {ShellTextNamespace, "Menu.Window.ResetLayout", "Reset Layout"},
    {ShellTextNamespace, "Menu.Window.ResetLayout.ToolTip", "Restores the default panel layout"},
    {ShellTextNamespace, "Notification.KeyBindingsSaveFailed",
     "Keyboard shortcuts could not be saved"},
    {ShellTextNamespace, "Notification.LayoutSaveFailed", "The panel layout could not be saved"},
    {ShellTextNamespace, "Progress.Dismiss", "Dismiss"},
    {ShellTextNamespace, "Progress.Cancel", "Cancel"},
    {ShellTextNamespace, "Progress.WindowTitle", "Working"},
    {ShellTextNamespace, "Panel.ElementTree.Name", "Element Tree"},
};

static_assert(sizeof(ShellTextTable) / sizeof(ShellTextTable[0]) ==
                  static_cast<usize>(ShellText::Count),
              "ShellTextTable must have one entry per ShellText");
static_assert(IsValidLocalizedTextTable(ShellTextTable),
              "ShellTextTable keys must be non-empty and unique");

inline const LocalizedTextDesc& ShellTextDesc(ShellText text) noexcept {
    return ShellTextTable[static_cast<usize>(text)];
}

// 셸 문맥으로 푼 셸 문자열이다(UI 부품은 StringView를 받는다 — 16.13절). 셸 화면보다 오래 산다.
class ShellTexts {
public:
    explicit ShellTexts(Allocator& allocator) noexcept : strings_(allocator) {
    }

    ShellTexts(const ShellTexts&) = delete;
    ShellTexts& operator=(const ShellTexts&) = delete;

    // 모든 문자열을 context로 한 번 푼다(이미 풀었으면 AlreadyExists — 넘긴 view가 무효가 되지
    // 않게. 언어 바꾸기는 셸을 다시 만든다, 16.13절). 오류: Text 만들기·풀기·할당 오류(원인을
    // Error로 남긴다).
    Result<void> Resolve(const TextContextSnapshot& context) noexcept;

    StringView Get(ShellText text) const noexcept {
        return strings_[static_cast<usize>(text)].View();
    }

private:
    Array<String> strings_;
};

} // namespace rocks::editor
