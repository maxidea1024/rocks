#include "ShellMessageLog.h"

#include "../MessageLog/MessageLogView.h"
#include "ShellContent.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/MessageLog/MessageLogRegistry.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellPanelIds.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MessageLogNameText = Loc("Shell.Panel.MessageLog.Name", "Message Log");

// Message Log 패널 내용을 만드는 함수다: 등록부를 보는 MessageLogView(복사는 OS 클립보드).
PanelContentFactory MessageLogPanel() noexcept {
    return PanelContentFactory::CreateLambda(
        [](const PanelContext& context) noexcept -> Result<SharedPtr<ui::Element>> {
            if (context.messageLogs == nullptr) {
                Log::Error(LogEditorFramework,
                           "The Message Log panel has no message log registry in its context");
                return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::InvalidArgument);
            }

            Allocator& allocator = context.allocator;
            const ui::Platform clipboard{.readClipboardText = &platform::ReadClipboardText,
                                         .writeClipboardText = &platform::WriteClipboardText};
            auto view = SharedPtr<MessageLogView>::TryMake(allocator, allocator, context.shaper,
                                                           *context.messageLogs, context.sourceCode,
                                                           clipboard);
            if (!view) {
                return Result<SharedPtr<ui::Element>>::Failure(view.Error());
            }

            if (auto ready = view.Value()->Initialize(); !ready) {
                Log::Error(LogEditorFramework, "The Message Log panel could not be built ({Error})",
                           ErrorCodeName(ready.Error()));
                return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
            }

            return Result<SharedPtr<ui::Element>>::Success(view.Value());
        });
}

} // namespace

Result<void> RegisterShellMessageLog(PanelRegistry& panels, MessageLogRegistry& logs) noexcept {
    PanelDesc desc{.id = ShellMessageLogPanelId,
                   .displayName = MessageLogNameText,
                   .owner = ShellModuleName,
                   .makeContent = MessageLogPanel(),
                   .icon = panel_icons::MessageLog,
                   .menu = PanelMenuPlace::Log};
    if (auto registered = panels.Register(Move(desc)); !registered) {
        Log::Error(LogEditorFramework, "Shell panel '{Panel}' could not be registered ({Error})",
                   ShellMessageLogPanelId, ErrorCodeName(registered.Error()));
        return registered;
    }

    // Output Log와 같은 닫힌 자리다(UE Message Log는 아래 묶음의 Output Log 옆 탭). Output Log가
    // 열려 있으면 그 묶음에 합류한다.
    if (auto placed = panels.SetClosedPlace(ShellMessageLogPanelId, ShellViewportPanelId,
                                            ui::DockSide::Bottom, ShellBottomPanelShare);
        !placed) {
        Log::Error(LogEditorFramework, "The Message Log place could not be declared ({Error})",
                   ErrorCodeName(placed.Error()));
        return placed;
    }

    PanelRegistry* registry = &panels;
    logs.SetShowAction(MessageLogRegistry::ShowAction::CreateLambda([registry]() noexcept {
        if (auto opened = registry->Open(ShellMessageLogPanelId); !opened) {
            Log::Warning(LogEditorFramework, "The Message Log panel could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
        }
    }));
    return Result<void>::Success();
}

} // namespace rocks::editor
