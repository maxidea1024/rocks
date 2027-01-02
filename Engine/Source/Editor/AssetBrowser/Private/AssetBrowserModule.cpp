#include "AssetBrowserCommands.h"
#include "AssetBrowserLog.h"
#include "Picker/AssetPathPicker.h"
#include "Picker/AssetPicker.h"
#include "ReferenceViewer/ReferenceViewerPanel.h"
#include "ReferenceViewer/ReferenceViewerTexts.h"
#include "Views/AssetBrowserMenus.h"
#include "Views/AssetBrowserView.h"

#include <AssetBrowser/AssetBrowserIds.h>
#include <AssetBrowser/AssetBrowserFavoriteSettings.generated.h>
#include <AssetBrowser/AssetBrowserUserSettings.generated.h>
#include <AssetBrowser/AssetBrowserUserSettings.h>
#include <AssetDatabase/AssetService.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <UiCore/Styles/CoreIcons.h>

// AssetBrowser 모듈의 수명 객체다(Docs/Design/RocksStrata 22장 STD46): Startup이 셸 확장 등록부에
// Asset Browser 패널을 등록하고(기본 배치에는 열지 않고 상태 표시줄 Content Drawer로 연다 — 20.10절
// STD163, UE 5와 같다) Reference Viewer 패널과 그 열기 연결을 단다(33.14절 4 — 배치에 자리가 없어
// 새 창에 열린다), 명령 셋 "Strata.AssetBrowser"를 올린다(Reference Viewer... Shift+Alt+R).
// Shutdown이 토큰을 놓는다.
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
    // 폴더 Save All은 셸 저장 서비스로 한다(36장 36.3절 13).
    panel.Value()->SetSaving(context.saving);
    // 끌어 놓기 결과·실패 알림은 셸 알림 목록이다(36장 36.3절 21).
    panel.Value()->SetNotifications(context.notifications);
    // 타일 그림은 셸 썸네일 서비스가 만든다(52장).
    panel.Value()->SetThumbnails(context.thumbnails);
    panel.Value()->SetSettings(context.settings);
    // 서랍이면 도구 줄 끝에 배치 단추가 온다(44.4.5절).
    panel.Value()->SetBarEnd(context.barEnd);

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
    picker.Value()->SetThumbnails(args.thumbnails);
    if (auto ready = picker.Value()->Initialize(Move(config)); !ready) {
        Log::Error(LogAssetBrowser, "The asset picker could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(picker.Value());
}

Result<SharedPtr<ui::Element>> MakePathPicker(const AssetPickerArgs& args,
                                              PathPickerConfig&& config) noexcept {
    if (args.allocator == nullptr || args.assets == nullptr || !args.shaper) {
        Log::Error(LogAssetBrowser,
                   "The path picker needs an allocator, the shell asset session and a text shaper");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto picker = SharedPtr<AssetPathPicker>::TryMake(
        *args.allocator, *args.allocator, *args.assets, args.types, args.kinds, args.shaper);
    if (!picker) {
        return Result<SharedPtr<ui::Element>>::Failure(picker.Error());
    }

    picker.Value()->KeepModule(args.lease);
    if (auto ready = picker.Value()->Initialize(Move(config)); !ready) {
        Log::Error(LogAssetBrowser, "The path picker could not be built ({Error})",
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

bool CheckReferenceViewerPanel(ui::Element& content,
                               const PanelSelfCheckContext& context) noexcept {
    auto* panel = ui::ElementCast<ReferenceViewerPanel>(&content);
    if (panel == nullptr) {
        Log::Error(LogAssetBrowser, "Shell self-test check failed: the Reference Viewer content is "
                                    "a ReferenceViewerPanel");
        return false;
    }

    return panel->SelfCheck(context);
}

class AssetBrowserModule final : public ModuleImplementation {
public:
    // Asset Browser 사용자 설정(Editor branch AssetBrowser·
    // AssetBrowserFavorites 절 — 52.4절 11, 22.5.2절)을 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        auto registered = context.RegisterSettings<AssetBrowserUserSettings>();
        return registered ? context.RegisterSettings<AssetBrowserFavoriteSettings>()
                          : Move(registered);
    }

    AssetBrowserModule() noexcept : commandSet_(allocator_), roots_(allocator_) {
    }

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
                       .makeContent = PanelContentFactory::CreateStatic(&MakeAssetBrowserPanel),
                       .icon = ui::icons::BrowseContent},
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
        shell_ = shell;
        // 경로 선택기(38장 세부 5 — New Level·Import Content 경로 대화상자 내용)다.
        auto pathPicker = shell->Extensions().RegisterPathPicker(
            {.make = PathPickerFactory::CreateStatic(&MakePathPicker), .lease = context.Lease()});
        if (!pathPicker) {
            Log::Error(LogAssetBrowser, "The path picker could not be registered ({Error})",
                       ErrorCodeName(pathPicker.Error()));
            Shutdown();
            return Result<void>::Failure(pathPicker.Error());
        }

        pathPicker_ = Move(pathPicker.Value());
        if (auto viewer = RegisterReferenceViewer(context); !viewer) {
            Shutdown();
            return viewer;
        }

        if (auto commands = RegisterCommands(context); !commands) {
            Shutdown();
            return commands;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        commandsToken_.Reset();
        viewerShow_.Reset();
        viewer_.Reset();
        pathPicker_.Reset();
        picker_.Reset();
        menus_.Reset();
        token_.Reset();
        live_ = WeakPtr<ReferenceViewerPanel>();
        roots_.Clear();
        shell_ = nullptr;
    }

private:
    // 명령 셋이다(33.14절 4). 정의는 한 번 만든다(다시 시작하면 같은 정의를 올린다). 패널 내용은
    // 열 때 지으므로 보기가 범위 목록을 만들 때 이미 올라와 있다.
    Result<void> RegisterCommands(ModuleStartContext& context) noexcept {
        const struct {
            Guid id;
            const TextLiteral& label;
            const TextLiteral& toolTip;
            ui::CommandChords chords;
        } definitions[] = {
            {AssetBrowserReferenceViewerCommand,
             AssetBrowserReferenceViewerCommandText,
             AssetBrowserReferenceViewerToolTipText,
             {.primary = AssetBrowserReferenceViewerChord, .secondary = {}}},
            {AssetBrowserPreviewAssetsCommand,
             AssetBrowserPreviewAssetsCommandText,
             AssetBrowserPreviewAssetsToolTipText,
             {.primary = AssetBrowserPreviewAssetsChord, .secondary = {}}},
            {AssetBrowserOpenCommand,
             AssetBrowserOpenCommandText,
             AssetBrowserOpenCommandToolTipText,
             {.primary = {.key = input::Key::Enter},
              .secondary = {.key = input::Key::E, .control = true}}},
            {AssetBrowserNewFolderCommand,
             AssetBrowserNewFolderCommandText,
             AssetBrowserNewFolderCommandToolTipText,
             {.primary = {.key = input::Key::N, .shift = true, .control = true}, .secondary = {}}},
            {AssetBrowserParentFolderCommand,
             AssetBrowserParentFolderCommandText,
             AssetBrowserParentFolderCommandToolTipText,
             {.primary = {.key = input::Key::Backspace, .control = true}, .secondary = {}}},
            {AssetBrowserSaveCommand,
             AssetBrowserSaveCommandText,
             AssetBrowserSaveCommandToolTipText,
             {.primary = {.key = input::Key::S, .control = true}, .secondary = {}}},
            {AssetBrowserShowInFolderCommand,
             AssetBrowserShowInFolderCommandText,
             AssetBrowserShowInFolderCommandToolTipText,
             {.primary = {.key = input::Key::B, .control = true}, .secondary = {}}},
            {AssetBrowserCopyPathCommand,
             AssetBrowserCopyPathCommandText,
             AssetBrowserCopyPathCommandToolTipText,
             {.primary = {.key = input::Key::C, .shift = true, .control = true}, .secondary = {}}}};
        for (const auto& definition : definitions) {
            if (commandSet_.Find(definition.id) != nullptr) {
                continue;
            }

            if (auto added = commandSet_.Add(definition.id, definition.label, definition.toolTip,
                                             definition.chords, AssetBrowserCommandsCategoryText);
                !added) {
                Log::Error(LogAssetBrowser,
                           "The Asset Browser commands could not be defined ({Error})",
                           ErrorCodeName(added.Error()));
                return added;
            }
        }

        auto token = shell_->Commands().RegisterSet(AssetBrowserCommandSetName, commandSet_,
                                                    context.Lease());
        if (!token) {
            Log::Error(LogAssetBrowser,
                       "The Asset Browser commands could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        commandsToken_ = Move(token.Value());
        return Result<void>::Success();
    }

    // Reference Viewer 패널(처음 닫힘 — 배치 자리 없음)과 열기 연결이다(33.14절 4).
    Result<void> RegisterReferenceViewer(ModuleStartContext& context) noexcept {
        auto panel = shell_->Extensions().RegisterPanel(
            {.panel = {.id = ReferenceViewerPanelId,
                       .displayName = ReferenceViewerNameText,
                       .owner = AssetBrowserModuleName,
                       .makeContent = PanelContentFactory::CreateRaw(
                           this, &AssetBrowserModule::MakeReferenceViewer),
                       .icon = panel_icons::ReferenceViewer,
                       .menu = PanelMenuPlace::Hidden},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckReferenceViewerPanel),
             .openOnRegister = false});
        if (!panel) {
            Log::Error(LogAssetBrowser,
                       "The Reference Viewer panel could not be registered ({Error})",
                       ErrorCodeName(panel.Error()));
            return Result<void>::Failure(panel.Error());
        }

        auto show = shell_->Extensions().RegisterReferenceViewer(
            {.show = ReferenceViewerShow::CreateRaw(this, &AssetBrowserModule::ShowReferences),
             .lease = context.Lease()});
        if (!show) {
            Log::Error(LogAssetBrowser,
                       "The Reference Viewer could not be connected to the shell ({Error})",
                       ErrorCodeName(show.Error()));
            return Result<void>::Failure(show.Error());
        }

        viewer_ = Move(panel.Value());
        viewerShow_ = Move(show.Value());
        return Result<void>::Success();
    }

    Result<SharedPtr<ui::Element>> MakeReferenceViewer(const PanelContext& context) noexcept {
        if (context.assets == nullptr || !context.shaper) {
            Log::Error(LogAssetBrowser,
                       "The Reference Viewer panel needs the shell asset session and text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        auto panel = SharedPtr<ReferenceViewerPanel>::TryMake(context.allocator, context.allocator,
                                                              context.assets->Service().Index(),
                                                              context.shaper);
        if (!panel) {
            return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
        }

        panel.Value()->SetKinds(context.kinds);
        panel.Value()->SetBrowsing(context.assetBrowsing);
        panel.Value()->SetMissingEditorReport(context.assets, context.notifications);
        // 패널 안에서 뿌리를 바꿔도(Make Root·두 번 누르기) 다시 열 때 그 뿌리를 보인다.
        auto* self = this;
        panel.Value()->SetOnRootsChanged(Delegate<void(Span<const AssetId>)>::CreateLambda(
            [self](Span<const AssetId> roots) noexcept { self->RememberRoots(roots); }));
        auto ready = panel.Value()->Initialize();
        // 닫았다가 다시 열면 마지막 뿌리를 다시 보인다.
        if (ready && !roots_.IsEmpty()) {
            ready = panel.Value()->SetRoots(roots_.View());
        }

        if (!ready) {
            Log::Error(LogAssetBrowser, "The Reference Viewer panel could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        live_ = WeakPtr<ReferenceViewerPanel>(panel.Value());
        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    // 다시 열 때 보일 뿌리를 기억한다(roots가 roots_ 자신일 수 있어 사본을 만든 뒤 바꾼다).
    void RememberRoots(Span<const AssetId> roots) noexcept {
        Array<AssetId> copy(allocator_);
        for (const AssetId& asset : roots) {
            if (auto pushed = copy.TryPushBack(asset); !pushed) {
                Log::Warning(LogAssetBrowser,
                             "The Reference Viewer roots could not be remembered ({Error}); the "
                             "panel reopens with the previous roots",
                             ErrorCodeName(pushed.Error()));
                return;
            }
        }

        roots_ = Move(copy);
    }

    // 패널을 열고(이미 열렸으면 앞으로) 살아 있는 패널에 뿌리를 준다.
    Result<void> ShowReferences(Span<const AssetId> assets) noexcept {
        if (assets.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        roots_.Clear();
        for (const AssetId& asset : assets) {
            if (auto pushed = roots_.TryPushBack(asset); !pushed) {
                roots_.Clear();
                return pushed;
            }
        }

        if (auto opened = shell_->Extensions().OpenPanel(ReferenceViewerPanelId); !opened) {
            Log::Warning(LogAssetBrowser, "The Reference Viewer could not open ({Error})",
                         ErrorCodeName(opened.Error()));
            return opened;
        }

        // 열 때 내용을 새로 지었으면 그때 뿌리를 받았다(다시 줘도 같다).
        const SharedPtr<ReferenceViewerPanel> live = live_.Lock();
        return live ? live->SetRoots(roots_.View()) : Result<void>::Success();
    }

    SystemAllocator allocator_;
    ui::CommandSet commandSet_;
    CommandSetToken commandsToken_;
    EditorShell* shell_ = nullptr;
    ShellExtensionToken token_;
    MenuOwnerToken menus_;
    ShellExtensionToken picker_;
    ShellExtensionToken pathPicker_;
    ShellExtensionToken viewer_;
    ShellExtensionToken viewerShow_;
    WeakPtr<ReferenceViewerPanel> live_;
    // 마지막으로 보인 뿌리다(다시 열 때 쓴다).
    Array<AssetId> roots_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::AssetBrowserModule, AssetBrowser)
