// Modes 패널의 등록과 열고 닫기(Docs/Design/RocksStrata 51.7절).
#include "EditorModesTab.h"

#include "../LevelEditorLog.h"
#include "EditorModesPanel.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ModesTabName = Loc("LevelEditor.Panel.Modes", "Modes");
// viewport 왼쪽의 기둥이다(UE 기본 배치에서 모드 탭의 몫).
constexpr float ModesTabShare = 0.23f;

Result<SharedPtr<ui::Element>> MakeModesTabContent(const PanelContext& context,
                                                   const EditorModesPanel::Args& args) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto panel = SharedPtr<EditorModesPanel>::TryMake(context.allocator, context, args);
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogLevelEditor, "The Modes panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Made::Failure(ready.Error());
    }

    return Made::Success(panel.Value());
}

} // namespace

EditorModesTab::~EditorModesTab() noexcept {
    Stop();
}

Result<void> EditorModesTab::Start(const Args& args) noexcept {
    if (args_.modes != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto listening = args.modes->AddListener(*this); !listening) {
        return listening;
    }

    args_ = args;
    auto panel = args_.extensions->RegisterPanel(
        {.panel = {.id = EditorModesPanelId,
                   .displayName = ModesTabName,
                   .owner = LevelEditorModuleName,
                   .makeContent = PanelContentFactory::CreateLambda(
                       [this](const PanelContext& context) noexcept {
                           return MakeModesTabContent(
                               context, {.modes = args_.modes, .tracker = args_.tracker});
                       })},
         .placement = {.relativeTo = ShellViewportPanelId,
                       .side = ui::DockSide::Left,
                       .share = ModesTabShare},
         .lease = args_.lease,
         .openOnRegister = false,
         .transient = true});
    if (!panel) {
        Stop();
        return Result<void>::Failure(panel.Error());
    }

    panel_ = Move(panel.Value());
    return Result<void>::Success();
}

void EditorModesTab::Stop() noexcept {
    if (args_.modes == nullptr) {
        return;
    }

    args_.modes->RemoveListener(*this);
    panel_.Reset();
    args_ = {};
}

void EditorModesTab::OnActiveModeChanged(EditorModeManager& modes, StringView) noexcept {
    const EditorMode* mode = modes.Active();
    if (mode != nullptr && mode->HasPanel()) {
        Open(modes);
    } else {
        Close();
    }
}

void EditorModesTab::Open(EditorModeManager& modes) noexcept {
    Result<void> opened = Result<void>::Success();
    for (usize index = 0; index < modes.Count(); ++index) {
        const EditorModeItem mode = modes.At(index);
        if (mode.active) {
            opened = args_.extensions->SetPanelTitle(EditorModesPanelId, mode.displayName->Clone());
            break;
        }
    }

    if (opened) {
        opened = args_.extensions->OpenPanel(EditorModesPanelId);
    }

    if (!opened) {
        Log::Error(LogLevelEditor,
                   "The Modes panel of the editor mode '{Mode}' could not be opened ({Error})",
                   modes.ActiveId(), ErrorCodeName(opened.Error()));
    }
}

void EditorModesTab::Close() noexcept {
    // 사용자가 이미 닫았거나(NotFound) 셸 실행이 끝났으면(NotReady) 할 일이 없다.
    const auto report = [](const Result<void>& done) noexcept {
        if (!done && done.Error() != ErrorCode::NotFound && done.Error() != ErrorCode::NotReady) {
            Log::Warning(LogLevelEditor, "The Modes panel could not be closed ({Error})",
                         ErrorCodeName(done.Error()));
        }
    };
    report(args_.extensions->ClosePanel(EditorModesPanelId));
    report(args_.extensions->SetPanelTitle(EditorModesPanelId, Text{}));
}

} // namespace rocks::editor
