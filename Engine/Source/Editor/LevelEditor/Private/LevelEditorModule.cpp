#include "LevelEditorLog.h"
#include "Outliner/OutlinerMenus.h"
#include "Outliner/OutlinerView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

// LevelEditor 모듈의 수명 객체다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63): Startup이
// 셸 확장 등록부에 Outliner 패널을 등록하고(주 영역 오른쪽 — UE 기본 오른쪽 위) 메뉴 등록부에
// Outliner 문맥 메뉴를 올리며(25장 STD82) Shutdown이 토큰을 놓는다. 레벨 열기는 셸(ShellLevels)
// 몫이다(STD62).
namespace rocks::editor {

namespace {

// 패널 표시 이름이다(지역화 문구 — 이 모듈 namespace).
constexpr TextLiteral OutlinerName = Loc("LevelEditor.Panel.Outliner", "Outliner");
// 기본 배치에서 붙는 패널(셸 주 영역 Tool Parts)과 자리·몫이다(STD63).
constexpr StringView ToolPartsPanelId = "ToolParts";
constexpr float OutlinerShare = 0.22f;

Result<SharedPtr<ui::Element>> MakeOutlinerPanel(const PanelContext& context) noexcept {
    if (context.levels == nullptr || !context.shaper) {
        Log::Error(LogLevelEditor,
                   "The Outliner panel needs the shell level session and text shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto panel = SharedPtr<OutlinerView>::TryMake(context.allocator, context.allocator,
                                                  *context.levels, context.shaper, context.assets);
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    panel.Value()->SetMenus(context.menus);
    panel.Value()->SetCommands(context.commands);
    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogLevelEditor, "The Outliner panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

bool CheckOutlinerPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    if (&content.GetType() != &OutlinerView::StaticType()) {
        Log::Error(LogLevelEditor,
                   "Shell self-test check failed: the Outliner content is an OutlinerView");
        return false;
    }

    return ui::StaticElementCast<OutlinerView>(content).SelfCheck(context);
}

class LevelEditorModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogLevelEditor, "The level editor needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto token = shell->Extensions().RegisterPanel(
            {.panel = {.id = OutlinerPanelId,
                       .displayName = OutlinerName,
                       .owner = LevelEditorModuleName,
                       .makeContent = PanelContentFactory::CreateStatic(&MakeOutlinerPanel)},
             .placement = {.relativeTo = ToolPartsPanelId,
                           .side = ui::DockSide::Right,
                           .share = OutlinerShare},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckOutlinerPanel)});
        if (!token) {
            Log::Error(LogLevelEditor, "The Outliner panel could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        auto menus = RegisterOutlinerMenus(shell->Menus(), context.Lease());
        if (!menus) {
            Log::Error(LogLevelEditor,
                       "The Outliner context menu could not be registered ({Error})",
                       ErrorCodeName(menus.Error()));
            token.Value().Reset();
            return Result<void>::Failure(menus.Error());
        }

        token_ = Move(token.Value());
        menus_ = Move(menus.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        menus_.Reset();
        token_.Reset();
    }

private:
    ShellExtensionToken token_;
    MenuOwnerToken menus_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::LevelEditorModule, LevelEditor)
