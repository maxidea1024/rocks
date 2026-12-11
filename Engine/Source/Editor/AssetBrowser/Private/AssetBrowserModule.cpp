#include "AssetBrowserLog.h"
#include "Picker/AssetPicker.h"
#include "Views/AssetBrowserMenus.h"
#include "Views/AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <UiCore/Styles/CoreIcons.h>

// AssetBrowser 모듈의 수명 객체다(Docs/Design/RocksStrata 22장 STD46): Startup이 셸 확장 등록부에
// Asset Browser 패널을 등록하고(기본 배치에는 열지 않고 상태 표시줄 Content Drawer로 연다 — 20.10절
// STD163, UE 5와 같다) Shutdown이 토큰을 놓는다.
namespace rocks::editor {

namespace {

// 패널 표시 이름이다(지역화 문구 — 이 모듈 namespace).
constexpr TextLiteral AssetBrowserName = Loc("AssetBrowser.Panel.Name", "Asset Browser");
// Content Drawer다(UE 상태 표시줄 "Content Drawer" — 20.10절 STD163).
constexpr StringView ContentDrawerId = "ContentDrawer";
constexpr TextLiteral ContentDrawerText = Loc("AssetBrowser.Drawer.Name", "Content Drawer");
constexpr TextLiteral ContentDrawerToolTipText =
    Loc("AssetBrowser.Drawer.ToolTip",
        "Opens a temporary Asset Browser above the status bar. It closes when you click "
        "elsewhere.");

// Content Drawer를 열면 검색 칸에 초점을 준다(UE와 같다).
SharedPtr<ui::Element> FocusContentDrawer(const SharedPtr<ui::Element>& content) noexcept {
    if (!content || &content->GetType() != &AssetBrowserView::StaticType()) {
        return content;
    }

    return ui::StaticElementCast<AssetBrowserView>(*content).SearchField();
}

Result<SharedPtr<ui::Element>> MakeAssetBrowserPanel(const PanelContext& context) noexcept {
    if (context.assets == nullptr || context.assetEvents == nullptr || !context.shaper) {
        Log::Error(LogAssetBrowser,
                   "The Asset Browser panel needs the shell asset session, asset events and text "
                   "shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto panel =
        SharedPtr<AssetBrowserView>::TryMake(context.allocator, context.allocator, *context.assets,
                                             *context.assetEvents, context.types, context.shaper);
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    // 에셋 두 번 누르기는 셸 여는 쪽 등록부로 간다(24.5절 세부 9).
    panel.Value()->SetKinds(context.kinds);
    // 문맥 메뉴는 셸 메뉴 등록부로 채운다(25장 STD82).
    panel.Value()->SetMenus(context.menus);
    panel.Value()->SetCommands(context.commands);
    // Inspector의 Use Selected·찾아가기가 이 보기를 쓴다(29장 ST6b3d 세부 5).
    panel.Value()->SetBrowsing(context.assetBrowsing, context.host, context.panel);

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogAssetBrowser, "The Asset Browser panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

// 셸 에셋 선택기 공장이다(Docs/Design/RocksStrata 33.13절 4 — UE CreateAssetPicker).
Result<SharedPtr<ui::Element>> MakeAssetPicker(const AssetPickerArgs& args,
                                               AssetPickerConfig&& config) noexcept {
    if (args.allocator == nullptr || args.assets == nullptr || !args.shaper) {
        Log::Error(
            LogAssetBrowser,
            "The asset picker needs an allocator, the shell asset session and a text shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto picker = SharedPtr<AssetPicker>::TryMake(*args.allocator, *args.allocator, *args.assets,
                                                  args.types, args.kinds, args.shaper);
    if (!picker) {
        return Result<SharedPtr<ui::Element>>::Failure(picker.Error());
    }

    picker.Value()->KeepModule(args.lease);
    if (auto ready = picker.Value()->Initialize(Move(config)); !ready) {
        Log::Error(LogAssetBrowser, "The asset picker could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(picker.Value());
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
             // UE 기본 배치의 Content Browser 1 닫힌 자리(뷰포트 아래 묶음 — 20.12절 STD168).
             .placement = {.relativeTo = ShellViewportPanelId,
                           .side = ui::DockSide::Bottom,
                           .share = ShellBottomPanelShare},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckAssetBrowserPanel),
             .openOnRegister = false,
             .drawer = {.id = ContentDrawerId,
                        .buttonText = ContentDrawerText,
                        .toolTip = ContentDrawerToolTipText,
                        .icon = ui::icons::BrowseContent,
                        .focus = ui::DrawerFocusTarget::CreateStatic(&FocusContentDrawer),
                        .order = PanelDrawerOrderContent,
                        .revealsAssets = true}});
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

        auto picker = shell->Extensions().RegisterAssetPicker(
            {.make = AssetPickerFactory::CreateStatic(&MakeAssetPicker), .lease = context.Lease()});
        if (!picker) {
            Log::Error(LogAssetBrowser, "The asset picker could not be registered ({Error})",
                       ErrorCodeName(picker.Error()));
            menus.Value().Reset();
            token.Value().Reset();
            return Result<void>::Failure(picker.Error());
        }

        token_ = Move(token.Value());
        menus_ = Move(menus.Value());
        picker_ = Move(picker.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        picker_.Reset();
        menus_.Reset();
        token_.Reset();
    }

private:
    ShellExtensionToken token_;
    MenuOwnerToken menus_;
    ShellExtensionToken picker_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::AssetBrowserModule, AssetBrowser)
