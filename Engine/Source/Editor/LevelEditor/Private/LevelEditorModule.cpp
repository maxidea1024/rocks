#include "LevelEditorLog.h"
#include "Outliner/OutlinerMenus.h"
#include "Outliner/OutlinerView.h"
#include "Placement/PlacementMenus.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <LevelEditor/LevelEditorIds.h>
#include <LevelEditor/PlacementUserSettings.generated.h>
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
// 기본 배치는 독 영역 오른쪽 가장자리의 기둥이다(Docs/Design/RocksStrata 20.9절 STD157 — UE
// LevelEditor_Layout_v1.8의 오른쪽 기둥, 몫 1 : 0.25).
constexpr float OutlinerShare = 0.2f;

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
    // 셸 안(Outliner는 레벨 세션이 있어야 선다)인데 창 명령 목록이 없으면 빈 화면 단추가 빠진다.
    if (!context.mainFrameCommands) {
        Log::Warning(LogLevelEditor,
                     "The Outliner has no main frame commands; the empty view shows no buttons");
    }

    panel.Value()->SetMainFrameCommands(context.mainFrameCommands);
    // 배치 묶음(Place Actor)이 찾는 레벨 편집 메뉴 문맥이다(36장 36.3절 17).
    panel.Value()->SetMenuContext({.levels = context.levels,
                                   .types = context.types,
                                   .settings = context.settings,
                                   .tryout = context.tryout});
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
    // 배치 사용자 설정(Editor branch Placement 절 — 36.3절 15)을 등록한다(HostSettings가 모듈 표
    // 순서로 부른다).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<PlacementUserSettings>();
    }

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
             .placement = {.side = ui::DockSide::Right, .share = OutlinerShare, .edge = true},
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

        // 배치 메뉴(Add 메뉴 Place Actors·Recent, Outliner Place Actor — 36장 36.3절 17)는 같은
        // 소유자로 더한다(모듈이 내려가면 함께 빠진다).
        if (auto placed = placement_.Register(shell->Menus(), menus.Value()); !placed) {
            Log::Error(LogLevelEditor, "The placement menus could not be registered ({Error})",
                       ErrorCodeName(placed.Error()));
            menus.Value().Reset();
            token.Value().Reset();
            return Result<void>::Failure(placed.Error());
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
    SystemAllocator allocator_;
    // 배치 메뉴다(메뉴 토큰보다 먼저 선언 — 토큰이 묶음을 뺀 뒤 부서진다).
    PlacementMenus placement_{allocator_};
    ShellExtensionToken token_;
    MenuOwnerToken menus_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::LevelEditorModule, LevelEditor)
