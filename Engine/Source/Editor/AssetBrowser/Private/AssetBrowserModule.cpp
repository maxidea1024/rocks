#include "AssetBrowserLog.h"
#include "Views/AssetBrowserMenus.h"
#include "Views/AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

// AssetBrowser 모듈의 수명 객체다(Docs/Design/RocksStrata 22장 STD46): Startup이 셸 확장 등록부에
// Asset Browser 패널을 등록하고(Output Log 탭 묶음 — 22.4절 5) Shutdown이 토큰을 놓는다.
namespace rocks::editor {

namespace {

// 패널 표시 이름이다(지역화 문구 — 이 모듈 namespace).
constexpr TextLiteral AssetBrowserName = Loc("AssetBrowser.Panel.Name", "Asset Browser");
// 기본 배치에서 붙는 패널이다(Output Log와 같은 탭 묶음 — UE 기본 배치처럼 아래 탭).
constexpr StringView OutputLogPanelId = "OutputLog";

Result<SharedPtr<ui::Element>> MakeAssetBrowserPanel(const PanelContext& context) noexcept {
    if (context.assets == nullptr || context.assetEvents == nullptr || !context.shaper) {
        Log::Error(LogAssetBrowser,
                   "The Asset Browser panel needs the shell asset session, asset events and text "
                   "shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto panel = SharedPtr<AssetBrowserView>::TryMake(context.allocator, context.allocator,
                                                      *context.assets, *context.assetEvents,
                                                      context.types, context.shaper, context.texts);
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    // 에셋 두 번 누르기는 셸 여는 쪽 등록부로 간다(24.5절 세부 9).
    panel.Value()->SetOpeners(context.openers);
    // 문맥 메뉴는 셸 메뉴 등록부로 채운다(25장 STD82).
    panel.Value()->SetMenus(context.menus);
    panel.Value()->SetCommands(context.commands);
    // Inspector의 Use Selected·찾아가기가 이 보기를 쓴다(29장 ST6b3d 세부 5).
    panel.Value()->SetBrowsing(context.assetBrowsing);

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogAssetBrowser, "The Asset Browser panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

bool CheckAssetBrowserPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    if (&content.GetType() != &AssetBrowserView::StaticType()) {
        Log::Error(LogAssetBrowser, "Shell self-test check failed: the Asset Browser content is an "
                                    "AssetBrowserView");
        return false;
    }

    return ui::StaticElementCast<AssetBrowserView>(content).SelfCheck(context);
}

class AssetBrowserModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogAssetBrowser, "The Asset Browser needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto token = shell->Extensions().RegisterPanel(
            {.panel = {.id = AssetBrowserPanelId,
                       .displayName = AssetBrowserName,
                       .owner = AssetBrowserModuleName,
                       .makeContent = PanelContentFactory::CreateStatic(&MakeAssetBrowserPanel)},
             .placement = {.relativeTo = OutputLogPanelId, .side = ui::DockSide::Center},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckAssetBrowserPanel)});
        if (!token) {
            Log::Error(LogAssetBrowser, "The Asset Browser panel could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        auto menus = RegisterAssetBrowserMenus(shell->Menus(), context.Lease());
        if (!menus) {
            Log::Error(LogAssetBrowser,
                       "The Asset Browser context menus could not be registered ({Error})",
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

ROCKS_IMPLEMENT_MODULE(rocks::editor::AssetBrowserModule, AssetBrowser)
