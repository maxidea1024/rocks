#include "InspectorActorLayout.h"
#include "InspectorDefaultSections.h"
#include "InspectorGalleryPage.h"
#include "InspectorLog.h"
#include "InspectorPanel.h"
#include "WorldSettingsPanel.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelIcons.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/ShellPanelIds.h>
#include <EditorFramework/Worlds/EditorWorldView.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorModuleApi.h>
#include <Inspector/InspectorUserSettings.generated.h>
#include <Inspector/InspectorUserSettings.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <Projects/EngineDirectory.h>
#include <TargetProfiles/TargetProfile.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

namespace {

// 모듈 이름이다(패널 owner).
constexpr StringView InspectorModuleName = "Inspector";

// Inspector 탭 하나다(29장 STD107·ST6d3b — UE Details·Details 2–4 탭). id는 패널 ID이자 보기
// 식별자(펼침·열 폭 저장 키 앞말)이고, 첫 탭만 처음 열린다(나머지는 Window 메뉴로 연다).
struct InspectorTab {
    StringView id;
    TextLiteral name;
    bool openOnRegister = false;
};

inline constexpr InspectorTab InspectorTabs[] = {
    {.id = InspectorDefaultViewId,
     .name = Loc("Inspector.Panel.Inspector", "Inspector"),
     .openOnRegister = true},
    {.id = "Inspector2", .name = Loc("Inspector.Panel.Inspector2", "Inspector 2")},
    {.id = "Inspector3", .name = Loc("Inspector.Panel.Inspector3", "Inspector 3")},
    {.id = "Inspector4", .name = Loc("Inspector.Panel.Inspector4", "Inspector 4")},
};
inline constexpr usize InspectorTabCount = sizeof(InspectorTabs) / sizeof(InspectorTabs[0]);
static_assert(InspectorTabCount == 4, "the module holds one view state per Inspector tab");

// 기본 자리는 Outliner 아래다(UE 기본 배치 오른쪽 아래 — Outliner 패널 ID는 LevelEditor 상수와
// 같다). 닫은 첫 탭은 그 자리로 되살아난다(20.12절 STD168).
constexpr StringView OutlinerPanelId = "Outliner";
// UE의 몫은 Outliner 0.4 : Details 1이다.
constexpr float InspectorShare = 1.0f / 1.4f;

// 엔진 설정 폴더 경로 버퍼의 byte 수다.
constexpr usize EnginePathBytes = 4096;
constexpr StringView EngineConfigFolder = "/Config";

// 플랫폼별 값의 더하기 메뉴가 보일 이름이다(29장 ST6d8): 엔진 Config/TargetProfiles의 id다(프로젝트
// 전용 프로파일은 없다 — ReadTargetProfile이 엔진 파일을 요구한다).
Result<void> ListPlatformNames(Array<String>& out) noexcept {
    char engine[EnginePathBytes];
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    String config(out.GetAllocator());
    auto joined = config.TryAssign(StringView(engine, found.Value()));
    if (joined) {
        joined = config.TryAppend(EngineConfigFolder);
    }

    if (!joined) {
        return joined;
    }

    return ListTargetProfileIds(platform::PhysicalFileSystem(), config.View(), out);
}

bool CheckInspectorPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    auto* panel = ui::ElementCast<InspectorPanel>(&content);
    if (panel == nullptr) {
        Log::Error(LogInspector,
                   "Shell self-test check failed: the Inspector content is an InspectorPanel");
        return false;
    }

    // 탭 넷이 등록되어 있다(나머지 탭은 셸 검사가 처음 닫혀 있는지 본다 — 29장 ST6d3b).
    bool tabs = context.panels != nullptr;
    for (const InspectorTab& tab : InspectorTabs) {
        tabs = tabs && context.panels->IsRegistered(tab.id);
    }

    if (!tabs) {
        Log::Error(LogInspector,
                   "Shell self-test check failed: the Inspector registers {Count} tabs",
                   InspectorTabCount);
    }

    return panel->SelfCheck(context) && tabs;
}

// World Settings 패널이다(41.3절 3 — UE SLevelEditor WorldSettings 탭, 기본 배치는 Details와 같은
// 묶음의 닫힌 탭).
constexpr TextLiteral WorldSettingsPanelName =
    Loc("Inspector.Panel.WorldSettings", "World Settings");
constexpr TextLiteral WorldSettingsPanelToolTip =
    Loc("Inspector.Panel.WorldSettingsToolTip",
        "Open the World Settings tab, in which global properties of the level can be viewed "
        "and edited.");
// 주 툴바 Settings 메뉴 항목이다(UE FLevelEditorCommands::WorldProperties — 첫 항목).
constexpr StringView WorldSettingsMenuEntryName = "WorldProperties";
constexpr TextLiteral WorldSettingsMenuLabel =
    Loc("Inspector.Menu.WorldSettings", "World Settings");
constexpr TextLiteral WorldSettingsMenuToolTip =
    Loc("Inspector.Menu.WorldSettingsToolTip", "Displays the world settings");
// 메뉴 항목 아이콘이다(Engine/Content/Editor/Icons/Toolbar/WorldSettings.svg).
constexpr ui::VectorImageKey WorldSettingsMenuIcon =
    ui::VectorImageKey::FromPath("Toolbar/WorldSettings");

bool CheckWorldSettingsPanel(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
    auto* panel = ui::ElementCast<WorldSettingsPanel>(&content);
    if (panel == nullptr) {
        Log::Error(LogInspector, "Shell self-test check failed: the World Settings content is a "
                                 "WorldSettingsPanel");
        return false;
    }

    return panel->SelfCheck(context);
}

// 일반 에셋 창 Inspector 보기 ID다(33장 33.10절 3 — 펼침·열 폭 기억 키 앞말, 창마다 같은 보기
// 상태를 쓴다).
constexpr StringView AssetDetailsViewId = "AssetDetails";

// 부품 갤러리 Inspector 쪽이다(29장 ST6e3).
constexpr StringView InspectorGalleryPageId = "Inspector";
constexpr TextLiteral InspectorGalleryPageName = Loc("Inspector.Gallery.Inspector", "Inspector");

bool CheckInspectorGalleryPage(ui::Element& content,
                               const PanelSelfCheckContext& context) noexcept {
    auto* page = ui::ElementCast<InspectorGalleryPage>(&content);
    if (page == nullptr) {
        Log::Error(LogInspector, "Shell self-test check failed: the Inspector gallery page content "
                                 "is an InspectorGalleryPage");
        return false;
    }

    return page->SelfCheck(context);
}

// Inspector 모듈 객체다(29장 STD107·STD112): 값 칸 등록부(기본 공장)·클래스 배치 등록부(Actor 기본
// 배치 — ST6d 세부 3)를 갖고 InspectorModuleApi로 내놓으며 셸 Inspector 탭 넷(첫 탭만 열림 —
// ST6d3b)을 등록한다. 내릴 때 패널을 먼저 닫고(토큰) 등록부를 비운다.
class InspectorModule final : public InspectorModuleApi {
public:
    InspectorModule() noexcept
        : editors_(allocator_), layouts_(allocator_),
          viewStates_{InspectorViewState(allocator_), InspectorViewState(allocator_),
                      InspectorViewState(allocator_), InspectorViewState(allocator_)},
          detailsState_(allocator_), worldSettingsState_(allocator_) {
        // 구획 단추는 Inspector 탭에서만 처음부터 보인다(UE SActorDetails bShowSectionSelector —
        // 다른 보기는 보기 메뉴로 켠다).
        for (InspectorViewState& state : viewStates_) {
            state.SetViewOptions({.showSections = true});
        }
    }

    // Inspector 사용자 설정(Editor branch Inspector 절 — 31장 STD137)을 등록한다(HostSettings가
    // 모듈 표 순서로 부른다).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<InspectorUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogInspector, "The Inspector needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        notifications_ = &shell->Notifications();
        auto registered = RegisterDefaultValueEditors(editors_);
        if (registered) {
            registered = editors_.SetPlatformNames(
                InspectorDefaultEditorsOwner,
                InspectorPlatformLister::CreateStatic(&ListPlatformNames));
        }

        if (registered) {
            registered = RegisterDefaultClassLayouts(layouts_);
        }

        if (registered) {
            registered = RegisterDefaultSections(layouts_);
        }

        if (!registered) {
            Log::Error(LogInspector,
                       "The Inspector value editors and layouts could not be registered ({Error})",
                       ErrorCodeName(registered.Error()));
            (void)editors_.UnregisterOwner(InspectorDefaultEditorsOwner);
            (void)layouts_.UnregisterOwner(InspectorDefaultLayoutsOwner);
            return registered;
        }

        for (usize index = 0; index < InspectorTabCount; ++index) {
            const InspectorTab& tab = InspectorTabs[index];
            // 첫 탭만 기본 배치 자리가 있다(UE Details — Details 2–4는 배치에 없어 새 창으로
            // 열린다, Docs/Design/RocksStrata 20.12절 STD168).
            PanelPlacement placement{};
            if (tab.openOnRegister) {
                placement = {.relativeTo = OutlinerPanelId,
                             .side = ui::DockSide::Bottom,
                             .share = InspectorShare};
            }

            auto token = shell->Extensions().RegisterPanel(
                {.panel = {.id = tab.id,
                           .displayName = tab.name,
                           .owner = InspectorModuleName,
                           .makeContent = PanelContentFactory::CreateLambda(
                               [this, index](const PanelContext& panelContext) noexcept {
                                   return MakePanel(panelContext, index);
                               }),
                           .icon = panel_icons::Details,
                           .menu = PanelMenuPlace::Inspector},
                 .placement = placement,
                 .lease = context.Lease(),
                 .selfCheck = index == 0 ? PanelSelfCheck::CreateStatic(&CheckInspectorPanel)
                                         : PanelSelfCheck{},
                 .openOnRegister = tab.openOnRegister});
            if (!token) {
                Log::Error(LogInspector,
                           "The Inspector panel {Panel} could not be registered ({Error})", tab.id,
                           ErrorCodeName(token.Error()));
                Shutdown();
                return Result<void>::Failure(token.Error());
            }

            tokens_[index] = Move(token.Value());
        }

        if (auto registered = RegisterWorldSettings(*shell, context); !registered) {
            Shutdown();
            return registered;
        }

        // 부품 갤러리 쪽이다(29장 ST6e3 — 갤러리 객체를 자기 장면에서 보인다).
        auto page = shell->Extensions().RegisterGalleryPage(
            {.id = InspectorGalleryPageId,
             .displayName = InspectorGalleryPageName,
             .owner = InspectorModuleName,
             .makeContent = PanelContentFactory::CreateLambda(
                 [this](const PanelContext& panelContext) noexcept {
                     return MakeGalleryPage(panelContext);
                 }),
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckInspectorGalleryPage)});
        if (!page) {
            Log::Error(LogInspector, "The Inspector gallery page could not be registered ({Error})",
                       ErrorCodeName(page.Error()));
            Shutdown();
            return Result<void>::Failure(page.Error());
        }

        galleryToken_ = Move(page.Value());
        // 일반 에셋 창 내용 공장이다(33장 STD150 — 셸이 창을, Inspector가 내용을 맡는다).
        auto details = shell->Extensions().RegisterAssetDetails(
            {.make = AssetDetailsFactory::CreateLambda(
                 [this](const AssetDetailsArgs& args) noexcept { return MakeDetails(args); }),
             .lease = context.Lease()});
        if (!details) {
            Log::Error(LogInspector,
                       "The Inspector asset details factory could not be registered ({Error})",
                       ErrorCodeName(details.Error()));
            Shutdown();
            return Result<void>::Failure(details.Error());
        }

        detailsToken_ = Move(details.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        // 에셋 창·패널·갤러리 쪽(값 칸 sync 위임 — 이 모듈 코드)을 먼저 닫는다.
        detailsToken_.Reset();
        galleryToken_.Reset();
        menus_.Reset();
        worldSettingsToken_.Reset();
        for (ShellExtensionToken& token : tokens_) {
            token.Reset();
        }

        (void)editors_.UnregisterOwner(InspectorDefaultEditorsOwner);
        (void)layouts_.UnregisterOwner(InspectorDefaultLayoutsOwner);
    }

    InspectorClassLayouts& ClassLayouts() noexcept override {
        return layouts_;
    }

    InspectorValueEditors& ValueEditors() noexcept override {
        return editors_;
    }

private:
    // World Settings 패널과 주 툴바 Settings 메뉴 첫 항목을 올린다(41.3절 3). 실패는 Error 로그와
    // 그 오류다(호출자가 Shutdown한다).
    Result<void> RegisterWorldSettings(EditorShell& shell, ModuleStartContext& context) noexcept {
        auto token = shell.Extensions().RegisterPanel(
            {.panel = {.id = ShellWorldSettingsPanelId,
                       .displayName = WorldSettingsPanelName,
                       .toolTip = WorldSettingsPanelToolTip,
                       .owner = InspectorModuleName,
                       .makeContent = PanelContentFactory::CreateLambda(
                           [this](const PanelContext& panelContext) noexcept {
                               return MakeWorldSettingsPanel(panelContext);
                           }),
                       .icon = panel_icons::WorldSettings},
             .placement = {.relativeTo = InspectorDefaultViewId, .side = ui::DockSide::Center},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateStatic(&CheckWorldSettingsPanel),
             .openOnRegister = false});
        if (!token) {
            Log::Error(LogInspector, "The World Settings panel could not be registered ({Error})",
                       ErrorCodeName(token.Error()));
            return Result<void>::Failure(token.Error());
        }

        worldSettingsToken_ = Move(token.Value());
        auto owner = shell.Menus().CreateOwner(InspectorModuleName, context.Lease());
        if (!owner) {
            Log::Error(LogInspector, "The Inspector menu owner could not be created ({Error})",
                       ErrorCodeName(owner.Error()));
            return Result<void>::Failure(owner.Error());
        }

        menus_ = Move(owner.Value());
        ShellExtensions* extensions = &shell.Extensions();
        auto added = shell.Menus().AddEntry(
            menus_, ShellToolBarSettingsMenuName, ShellToolBarSettingsMenuSection,
            {.kind = MenuEntryKind::Action,
             .name = WorldSettingsMenuEntryName,
             .label = WorldSettingsMenuLabel,
             .action = {.execute = Delegate<void()>::CreateLambda([extensions]() noexcept {
                            if (auto opened = extensions->OpenPanel(ShellWorldSettingsPanelId);
                                !opened) {
                                Log::Warning(LogInspector,
                                             "The World Settings panel could not be opened "
                                             "({Error})",
                                             ErrorCodeName(opened.Error()));
                            }
                        }),
                        .icon = WorldSettingsMenuIcon,
                        .toolTip = WorldSettingsMenuToolTip},
             .insert = {.position = MenuInsertPosition::First}});
        if (!added) {
            Log::Error(LogInspector,
                       "The World Settings menu entry could not be registered ({Error})",
                       ErrorCodeName(added.Error()));
        }

        return added;
    }

    // World Settings 패널 내용이다(41.3절 1 — 보기 기억 하나).
    Result<SharedPtr<ui::Element>> MakeWorldSettingsPanel(const PanelContext& context) noexcept {
        if (context.levels == nullptr || !context.shaper) {
            Log::Error(LogInspector,
                       "The World Settings panel needs the shell level session and text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto panel = SharedPtr<WorldSettingsPanel>::TryMake(
            context.allocator, context.allocator, *context.levels, context.shaper, platform,
            editors_, layouts_,
            InspectorAssetContext{.assets = context.assets,
                                  .browsing = context.assetBrowsing,
                                  .kinds = context.kinds,
                                  .thumbnails = context.thumbnails},
            worldSettingsState_, preferences_);
        if (!panel) {
            return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
        }

        panel.Value()->AttachSettings(context.settings);
        panel.Value()->SetMenus(context.menus);
        panel.Value()->SetNotifications(context.notifications);
        if (auto ready = panel.Value()->Initialize(); !ready) {
            Log::Error(LogInspector, "The World Settings panel could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    // tab번째 탭(InspectorTabs)의 패널 내용이다 — 그 탭의 보기 기억을 쓴다.
    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context, usize tab) noexcept {
        if (context.levels == nullptr || !context.shaper) {
            Log::Error(LogInspector,
                       "The Inspector panel needs the shell level session and text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        // Tryout이 돌면 게임 World를 보인다(54장 STD371 — Outliner와 같은 것을 나눠 쓴다).
        EditorWorldSource& worlds = context.worldView != nullptr
                                        ? static_cast<EditorWorldSource&>(*context.worldView)
                                        : static_cast<EditorWorldSource&>(*context.levels);
        auto panel = SharedPtr<InspectorPanel>::TryMake(
            context.allocator, context.allocator, *context.levels, worlds, context.shaper, platform,
            editors_, layouts_,
            InspectorAssetContext{.assets = context.assets,
                                  .browsing = context.assetBrowsing,
                                  .kinds = context.kinds,
                                  .thumbnails = context.thumbnails},
            InspectorTabs[tab].id, viewStates_[tab], preferences_);
        if (!panel) {
            return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
        }

        panel.Value()->AttachSettings(context.settings);
        panel.Value()->SetShell({.commands = context.commands,
                                 .tryout = context.tryout,
                                 .levelKeys = context.levelKeys,
                                 .notifications = context.notifications});
        if (auto ready = panel.Value()->Initialize(); !ready) {
            Log::Error(LogInspector, "The Inspector panel could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    // 일반 에셋 창 내용이다(대표 에셋 객체 하나를 보인다 — 잠금 없음). release는 빈 대상으로 문서
    // 구독을 푼다.
    Result<AssetDetailsContent> MakeDetails(const AssetDetailsArgs& args) noexcept {
        if (args.allocator == nullptr || args.document == nullptr || args.commands == nullptr ||
            (args.object.IsNull() && !args.emptyText) || !args.shaper) {
            Log::Error(LogInspector,
                       "The asset details need an allocator, document, commands, object and text "
                       "shaper ({Document}, {Object})",
                       args.document != nullptr, !args.object.IsNull());
            return Result<AssetDetailsContent>::Failure(ErrorCode::InvalidArgument);
        }

        Allocator& allocator = *args.allocator;
        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto view = SharedPtr<InspectorView>::TryMake(allocator, allocator, args.shaper, platform);
        if (!view) {
            return Result<AssetDetailsContent>::Failure(view.Error());
        }

        SharedPtr<InspectorView> made = view.Value();
        if (auto ready = made->Initialize({.editors = &editors_,
                                           .viewId = AssetDetailsViewId,
                                           .state = &detailsState_,
                                           .layouts = &layouts_,
                                           .preferences = &preferences_,
                                           .notifications = notifications_,
                                           .instanceLayouts = args.instanceLayouts,
                                           .emptyText = args.emptyText,
                                           .customFilter = args.customFilter});
            !ready) {
            Log::Error(LogInspector, "The asset details view could not be built ({Error})",
                       ErrorCodeName(ready.Error()));
            return Result<AssetDetailsContent>::Failure(ready.Error());
        }

        made->SetAssetContext({.assets = args.assets,
                               .browsing = args.browsing,
                               .kinds = args.kinds,
                               .thumbnails = args.thumbnails});
        // 처음 대상이다. release가 비우면 retarget도 끝난다.
        struct AssetTarget {
            EditDocument* document = nullptr;
            EditCommands* commands = nullptr;
            ObjectHandle object{};
        };
        auto asset = SharedPtr<AssetTarget>::TryMake(
            allocator, AssetTarget{args.document, args.commands, args.object});
        if (!asset) {
            return Result<AssetDetailsContent>::Failure(asset.Error());
        }

        const auto show = [made, asset = asset.Value()](
                              const AssetDetailsTargets& targets) noexcept -> Result<void> {
            if (asset->document == nullptr) {
                return Result<void>::Failure(ErrorCode::WrongContext);
            }

            if (targets.document == nullptr) {
                if (asset->object.IsNull()) {
                    return made->SetTargets({});
                }

                const ObjectHandle objects[] = {asset->object};
                return made->SetTargets(
                    {.document = asset->document, .commands = asset->commands, .objects = objects});
            }

            return made->SetTargets({.document = targets.document,
                                     .commands = targets.commands,
                                     .objects = targets.objects,
                                     .defaults = targets.defaults});
        };
        if (auto shown = show({}); !shown) {
            (void)made->SetTargets({});
            return Result<AssetDetailsContent>::Failure(shown.Error());
        }

        AssetDetailsContent content;
        content.element = made;
        content.release = Delegate<void()>::CreateLambda([made, asset = asset.Value()]() noexcept {
            asset->document = nullptr;
            (void)made->SetTargets({});
        });
        content.retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateLambda(show);
        return Result<AssetDetailsContent>::Success(Move(content));
    }

    // 부품 갤러리 Inspector 쪽 내용이다(고를 때 만든다 — 장면도 그때 선다).
    Result<SharedPtr<ui::Element>> MakeGalleryPage(const PanelContext& context) noexcept {
        if (!context.shaper) {
            Log::Error(LogInspector, "The Inspector gallery page needs the shell text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto page = SharedPtr<InspectorGalleryPage>::TryMake(context.allocator, context.allocator,
                                                             context.shaper, platform, editors_,
                                                             layouts_, preferences_);
        if (!page) {
            return Result<SharedPtr<ui::Element>>::Failure(page.Error());
        }

        page.Value()->AttachSettings(context.settings);
        page.Value()->SetNotifications(context.notifications);
        if (auto ready = page.Value()->Initialize(); !ready) {
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        return Result<SharedPtr<ui::Element>>::Success(page.Value());
    }

    SystemAllocator allocator_;
    InspectorValueEditors editors_;
    // 클래스 배치 등록부다(29장 ST6d 세부 2·3 — 기본 배치는 Actor Transform).
    InspectorClassLayouts layouts_;
    // 탭마다의 보기 설정·펼침 기억이다(패널을 닫았다 열어도 같다 — 29장 ST6c1 세부 8·ST6d3b).
    InspectorViewState viewStates_[InspectorTabCount];
    // Inspector 사용자 설정이다(배율 잠금 — 탭마다가 아니라 하나, 29장 ST6d2c2·31장 세부 12).
    InspectorPreferences preferences_;
    // 셸 알림이다(셸 모듈 수명 — Startup이 둔다).
    EditorNotifications* notifications_ = nullptr;
    // 일반 에셋 창 보기 기억이다(창마다 따로 두지 않는다 — 33.10절 3).
    InspectorViewState detailsState_;
    // World Settings 패널 보기 기억이다(41.3절 1).
    InspectorViewState worldSettingsState_;
    ShellExtensionToken tokens_[InspectorTabCount];
    ShellExtensionToken worldSettingsToken_;
    // 주 툴바 Settings 메뉴 항목의 소유자다.
    MenuOwnerToken menus_;
    ShellExtensionToken galleryToken_;
    ShellExtensionToken detailsToken_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::InspectorModule, Inspector)
