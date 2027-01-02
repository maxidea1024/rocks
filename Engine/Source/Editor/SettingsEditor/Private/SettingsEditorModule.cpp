#include "LanguageOptionCells.h"
#include "SessionSectionEditing.h"
#include "SettingsCatalog.h"
#include "SettingsEditorLog.h"
#include "SettingsPanel.h"
#include "SettingsProjectWrite.h"
#include "SettingsSessionHost.h"
#include "SettingsView.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Module/ModuleEntry.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.generated.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorShellApi/EditorShell.h>
#include <Inspector/InspectorModuleApi.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <Platform/File.h>
#include <PlatformWindow/Clipboard.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 모듈 이름이다(패널·메뉴 owner).
constexpr StringView SettingsEditorModuleName = "SettingsEditor";

// 설정 패널 하나다(31장 세부 13 — UE Editor Preferences·Project Settings 탭). 글은 UE와 같다.
struct SettingsPanelInfo {
    StringView id;
    SettingsContainer container;
    TextLiteral name;
    TextLiteral menuLabel;
    TextLiteral menuToolTip;
};

inline constexpr SettingsPanelInfo SettingsPanelInfos[] = {
    {.id = "SettingsEditor.EditorPreferences",
     .container = SettingsContainer::EditorPreferences,
     .name = Loc("SettingsEditor.Panel.EditorPreferences", "Editor Preferences"),
     .menuLabel = Loc("SettingsEditor.Menu.EditorPreferences", "Editor Preferences..."),
     .menuToolTip = Loc("SettingsEditor.Menu.EditorPreferencesToolTip",
                        "Configure the behavior and features of this editor")},
    {.id = "SettingsEditor.ProjectSettings",
     .container = SettingsContainer::ProjectSettings,
     .name = Loc("SettingsEditor.Panel.ProjectSettings", "Project Settings"),
     .menuLabel = Loc("SettingsEditor.Menu.ProjectSettings", "Project Settings..."),
     .menuToolTip = Loc("SettingsEditor.Menu.ProjectSettingsToolTip",
                        "Change the settings of the currently loaded project")},
};
// 툴바 Play Options 메뉴의 끝 묶음이다(UE PlayInSettings "Advanced Settings...").
constexpr StringView PlaySettingsSection = "PlaySettings";
constexpr TextLiteral PlaySettingsText =
    Loc("SettingsEditor.Menu.PlaySettings", "Advanced Settings...");
constexpr TextLiteral PlaySettingsToolTip = Loc("SettingsEditor.Menu.PlaySettingsToolTip",
                                                "Open the settings that control how Tryout plays");

inline constexpr usize SettingsPanelCount =
    sizeof(SettingsPanelInfos) / sizeof(SettingsPanelInfos[0]);

// SettingsEditor 모듈 객체다(Docs/Design/RocksStrata 31장): 절 덮어쓰기 등록부와 설정 세션
// 수명(세부 11)을 갖고 등록부를 SettingsEditorModuleApi로 내놓는다. 패널 둘과 Edit › Configuration
// 항목 둘, Play Options의 설정 열기 항목을 등록한다(세부 13). 내릴 때 메뉴·패널을 먼저 놓고 남은
// 세션을 내린다.
class SettingsEditorModule final : public SettingsEditorModuleApi {
public:
    SettingsEditorModule() noexcept
        : sections_(allocator_), sessions_(allocator_, sections_, platform::PhysicalFileSystem()) {
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        shell_ = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        inspector_ = context.Loader().Find<InspectorModuleApi>(InspectorModuleApi::ModuleName);
        if (shell_ == nullptr || inspector_ == nullptr) {
            Log::Error(LogSettingsEditor,
                       "The settings screen needs the shell and Inspector modules");
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 쓰기·재시작 알림이 셸 알림 목록과 재시작 요청을 쓴다(31장 세부 14 c3).
        sessions_.SetShellServices(&shell_->Notifications(), &shell_->Extensions());

        // 언어 칸은 언어 이름 후보 콤보다(Localization 8.4절 LZ5e5b4). 등록하지 못한 필드는 이미
        // Warning을 남겼고 그 칸만 태그 후보 콤보다. 칸은 아래 패널(모듈 lease)의 Inspector
        // 보기에만 생긴다.
        (void)RegisterLanguageCells(inspector_->ValueEditors());

        for (usize index = 0; index < SettingsPanelCount; ++index) {
            const SettingsPanelInfo& info = SettingsPanelInfos[index];
            auto token = shell_->Extensions().RegisterPanel(
                {.panel = {.id = info.id,
                           .displayName = info.name,
                           .owner = SettingsEditorModuleName,
                           .makeContent = PanelContentFactory::CreateLambda(
                               [this, index](const PanelContext& panelContext) noexcept {
                                   return MakePanel(panelContext, index);
                               }),
                           .windowSize = PanelEditorWindowSize,
                           .icon = ui::icons::Settings,
                           .menu = PanelMenuPlace::Hidden},
                 .lease = context.Lease(),
                 // 셸 self-test가 패널을 열어 부르고 닫는다(31장 세부 15).
                 .selfCheck = PanelSelfCheck::CreateLambda(
                     [this](ui::Element& content, const PanelSelfCheckContext& check) noexcept {
                         auto* panel = ui::ElementCast<SettingsPanel>(&content);
                         if (panel == nullptr) {
                             Log::Error(LogSettingsEditor,
                                        "Shell self-test check failed: the settings panel content "
                                        "is a settings panel");
                             return false;
                         }

                         return panel->SelfCheck(check, shell_->Menus());
                     }),
                 .openOnRegister = false});
            if (!token) {
                Log::Error(LogSettingsEditor,
                           "The settings panel {Panel} could not be registered ({Error})", info.id,
                           ErrorCodeName(token.Error()));
                Shutdown();
                return Result<void>::Failure(token.Error());
            }

            panels_[index] = Move(token.Value());
        }

        if (auto menus = RegisterMenus(context); !menus) {
            Log::Error(LogSettingsEditor,
                       "The settings menu entries could not be registered ({Error})",
                       ErrorCodeName(menus.Error()));
            Shutdown();
            return menus;
        }

        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        menus_.Reset();
        for (ShellExtensionToken& token : panels_) {
            token.Reset();
        }

        sessions_.Shutdown();
        sessions_.SetShellServices(nullptr, nullptr);
        // 필드 공장은 이 모듈 코드다 — 패널(Inspector 보기)을 놓은 뒤 지운다.
        if (inspector_ != nullptr) {
            (void)inspector_->ValueEditors().UnregisterOwner(LanguageCellsOwner);
        }
    }

    SettingsSections& Sections() noexcept override {
        return sections_;
    }

    bool CanWriteProjectSettings(const config::ConfigContext& config) noexcept override {
        return CanWriteProjectSettingsLayer(config);
    }

    Result<ProjectSettingWrite> WriteProjectSetting(config::ConfigContext& config, TypeId type,
                                                    StringView field,
                                                    StringView jsonValue) noexcept override {
        return WriteProjectSettingField(allocator_, config, platform::PhysicalFileSystem(), type,
                                        field, jsonValue);
    }

    Result<UniquePtr<SettingsSectionEditing>> EditSection(config::ConfigContext& config,
                                                          ModuleLoader& modules,
                                                          TypeId type) noexcept override {
        return SessionSectionEditing::Make(allocator_, sessions_, config, modules, type);
    }

    Result<void> ShowSection(config::ConfigContext& config, TypeId type) noexcept override {
        Result<void> shown = SelectSection(config, type);
        if (!shown) {
            Log::Warning(LogSettingsEditor, "The settings section could not be shown ({Error})",
                         ErrorCodeName(shown.Error()));
        }

        return shown;
    }

private:
    Result<void> SelectSection(config::ConfigContext& config, TypeId type) noexcept {
        auto container = SettingsCatalog::FindContainer(allocator_, config, type);
        if (!container) {
            return Result<void>::Failure(container.Error());
        }

        for (usize index = 0; index < SettingsPanelCount; ++index) {
            if (SettingsPanelInfos[index].container != container.Value()) {
                continue;
            }

            if (auto opened = shell_->Extensions().OpenPanel(SettingsPanelInfos[index].id);
                !opened) {
                return opened;
            }

            const SharedPtr<SettingsPanel> panel = openPanels_[index].Lock();
            return panel && panel->View() != nullptr ? panel->View()->Select(type)
                                                     : Result<void>::Failure(ErrorCode::NotReady);
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // Edit › Configuration과 주 툴바 Settings 콤보(Docs/Design/RocksStrata 20.11절 STD166 — UE
    // Quick Settings)에 항목 둘씩이다(누르면 패널을 연다 — 실패는 Warning).
    Result<void> RegisterMenus(ModuleStartContext& context) noexcept {
        auto owner = shell_->Menus().CreateOwner(SettingsEditorModuleName, context.Lease());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        menus_ = Move(owner.Value());
        ShellExtensions* extensions = &shell_->Extensions();
        const struct {
            StringView menu;
            StringView section;
        } places[] = {{ShellEditMenuName, ShellEditConfigurationSection},
                      {ShellHomeEditMenuName, ShellEditConfigurationSection},
                      {AssetEditorEditMenuName, ShellEditConfigurationSection},
                      {ShellToolBarSettingsMenuName, ShellToolBarSettingsMenuSection}};
        for (const auto& place : places) {
            for (const SettingsPanelInfo& info : SettingsPanelInfos) {
                const StringView id = info.id;
                auto added = shell_->Menus().AddEntry(
                    menus_, place.menu, place.section,
                    {.kind = MenuEntryKind::Action,
                     .name = id,
                     .label = info.menuLabel,
                     .action = {
                         .execute = Delegate<void()>::CreateLambda([extensions, id]() noexcept {
                             if (auto opened = extensions->OpenPanel(id); !opened) {
                                 Log::Warning(LogSettingsEditor,
                                              "The settings panel {Panel} could not be opened "
                                              "({Error})",
                                              id, ErrorCodeName(opened.Error()));
                             }
                         }),
                         .toolTip = info.menuToolTip}});
                // UE Edit 메뉴는 두 설정 사이에 Keyboard Shortcuts...를 둔다. 툴바 콤보에는 없다.
                if (added && place.section == ShellEditConfigurationSection &&
                    info.container == SettingsContainer::EditorPreferences) {
                    added =
                        shell_->Menus().AddEntry(menus_, place.menu, place.section,
                                                 {.kind = MenuEntryKind::Command,
                                                  .name = "KeyboardShortcuts",
                                                  .command = MainFrameKeyboardShortcutsCommand});
                }

                if (!added) {
                    return added;
                }
            }
        }

        // Play Options와 Tryout viewport 툴바에서 Tryout 설정 절을 바로 연다(53.5c·53.5d절).
        if (auto added = AddPlaySettings(ShellPlayOptionsMenuName); !added) {
            return added;
        }

        return AddPlaySettings(ShellTryoutViewportSettingsMenuName);
    }

    // menu에 "Advanced Settings..."를 더한다. 설정 문맥이 없는 셸에는 없다.
    Result<void> AddPlaySettings(StringView menuName) noexcept {
        SettingsEditorModule* self = this;
        return shell_->Menus().AddDynamicSection(
            menus_, menuName, {.name = PlaySettingsSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     const auto* level = fill.Find<LevelEditorMenuContext>();
                     config::ConfigContext* settings = level != nullptr ? level->settings : nullptr;
                     if (settings == nullptr) {
                         return Result<void>::Success();
                     }

                     menu.AddSeparator();
                     menu.AddEntry(
                         PlaySettingsText,
                         {.execute = Delegate<void()>::CreateLambda([self, settings]() noexcept {
                              (void)self->ShowSection(*settings,
                                                      GeneratedType<TryoutPlaySettings>::Id());
                          }),
                          .icon = ui::icons::Settings,
                          .toolTip = PlaySettingsToolTip});
                     return Result<void>::Success();
                 })});
    }

    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context, usize index) noexcept {
        if (!context.shaper) {
            Log::Error(LogSettingsEditor, "The settings panel needs the shell text shaper");
            return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
        }

        const SettingsPanelInfo& info = SettingsPanelInfos[index];
        const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                    .writeClipboardText = &platform::WriteClipboardText};
        auto panel = SharedPtr<SettingsPanel>::TryMake(context.allocator, context.allocator,
                                                       context.shaper, platform);
        if (!panel) {
            return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
        }

        if (auto ready = panel.Value()->Initialize({.host = &sessions_,
                                                    .container = info.container,
                                                    .panelId = info.id,
                                                    .editors = &inspector_->ValueEditors(),
                                                    .layouts = &inspector_->ClassLayouts()},
                                                   context);
            !ready) {
            Log::Error(LogSettingsEditor, "The settings panel {Panel} could not be built ({Error})",
                       info.id, ErrorCodeName(ready.Error()));
            return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
        }

        openPanels_[index] = panel.Value();
        return Result<SharedPtr<ui::Element>>::Success(panel.Value());
    }

    SystemAllocator allocator_;
    SettingsSections sections_;
    SettingsSessionHost sessions_;
    EditorShell* shell_ = nullptr;
    InspectorModuleApi* inspector_ = nullptr;
    ShellExtensionToken panels_[SettingsPanelCount];
    // 마지막으로 만든 패널 내용이다(닫으면 빈다).
    WeakPtr<SettingsPanel> openPanels_[SettingsPanelCount];
    MenuOwnerToken menus_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::SettingsEditorModule, SettingsEditor)
