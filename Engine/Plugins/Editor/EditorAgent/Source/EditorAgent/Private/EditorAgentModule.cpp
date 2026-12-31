#include <Base/Compiler.h>
#include <Core/Module/ModuleEntry.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AssistantAskMenus.h"
#include "AssistantPanel.h"
#include "AssistantPanelId.h"
#include "AssistantSelfCheck.h"
#include "AssistantStatus.h"
#include "AssistantStyle.h"
#include "EditorAgentLog.h"
#include "EditorAgentService.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorAgent/AgentChatUserSettings.generated.h>
#include <EditorAgent/AgentChatUserSettings.h>
#include <EditorFramework/Menus/MenuOwnerToken.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ElementHelpExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <ModuleLoader/ModuleLoader.h>
#include <ModuleLoader/ModuleStartContext.h>

namespace rocks::editor {

namespace {

constexpr StringView AgentModuleName = "EditorAgent";
constexpr StringView AgentWindowSection = "EditorAgent";
constexpr Vec2 AgentPanelWindowSize{480, 720};
// 창 옆 칸의 폭이다. 이보다 좁으면 입력 칸의 단추가 한 줄에 들어가지 않는다.
constexpr PanelSidePlace AgentPanelSide{.width = 480, .minWidth = 320};
// 사용자가 탭으로 옮겼을 때 오른쪽 기둥이 차지할 몫이다.
constexpr float AgentPanelShare = 0.3f;

// AI 에이전트 연결 모듈이다(Docs/Design/EditorAgent). 셸의 프레임마다 할 일로 등록한다. 셸이 첫
// 프레임을 돌 때 연결을 받기 시작하므로 창 없는 명령에서는 채널을 열지 않는다.
class EditorAgentModule final : public ModuleImplementation {
public:
    // HostSettings가 Startup보다 먼저 부른다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<AgentChatUserSettings>();
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto* shell = context.Loader().Find<EditorShell>(EditorShell::ModuleName);
        if (shell == nullptr) {
            Log::Error(LogEditorAgent, "The editor agent needs the shell module {Module}",
                       StringView(EditorShell::ModuleName));
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto service = UniquePtr<EditorAgentService>::TryMake(
            allocator_, allocator_, shell->Extensions(), context.Services());
        if (!service) {
            return Result<void>::Failure(service.Error());
        }

        service_ = Move(service.Value());
        auto frames = shell->Extensions().RegisterFrameExtension(
            {.owner = AgentModuleName,
             .update = Delegate<void()>::CreateRaw(this, &EditorAgentModule::Update),
             .needsFrames =
                 Delegate<bool()>::CreateRaw(service_.Get(), &EditorAgentService::NeedsFrames),
             .detach = Delegate<void()>::CreateRaw(service_.Get(), &EditorAgentService::Detach),
             .lease = context.Lease()});
        if (!frames) {
            Log::Error(LogEditorAgent, "The editor agent could not join the shell ({Error})",
                       ErrorCodeName(frames.Error()));
            return Result<void>::Failure(frames.Error());
        }

        frames_ = Move(frames.Value());
        shell_ = shell;
        Result<void> shown = RegisterPanel(context);
        if (shown) {
            shown = RegisterMenu(context);
        }

        if (shown) {
            shown = RegisterAskMenus(context);
        }

        if (shown) {
            shown = RegisterStatus(context);
        }

        if (shown) {
            shown = RegisterHelp(context);
        }

        if (shown) {
            shown = RegisterExitQuestion(context);
        }

        if (!shown) {
            Log::Error(LogEditorAgent, "The Assistant window could not be registered ({Error})",
                       ErrorCodeName(shown.Error()));
            Shutdown();
        }

        return shown;
    }

    void Shutdown() noexcept override {
        exit_.Reset();
        help_.Reset();
        status_.Reset();
        askMenus_.Reset();
        menus_.Reset();
        panel_.Reset();
        frames_.Reset();
        service_.Reset();
    }

private:
    Result<void> RegisterPanel(ModuleStartContext& context) noexcept {
        auto panel = shell_->Extensions().RegisterPanel(
            {.panel = {.id = AssistantPanelId,
                       .displayName = AssistantPanelName,
                       .owner = AgentModuleName,
                       .makeContent = PanelContentFactory::CreateRaw(
                           service_.Get(), &EditorAgentService::MakePanel),
                       .windowSize = AgentPanelWindowSize,
                       .icon = assistant_icons::Assistant,
                       .side = AgentPanelSide},
             .placement = {.side = ui::DockSide::Right, .share = AgentPanelShare, .edge = true},
             .lease = context.Lease(),
             .selfCheck = PanelSelfCheck::CreateRaw(this, &EditorAgentModule::SelfCheck),
             .openOnRegister = false});
        if (!panel) {
            return Result<void>::Failure(panel.Error());
        }

        panel_ = Move(panel.Value());
        return Result<void>::Success();
    }

    bool SelfCheck(ui::Element& content, const PanelSelfCheckContext& context) noexcept {
        auto* panel = ui::ElementCast<AssistantPanel>(&content);
        if (panel == nullptr) {
            Log::Error(LogEditorAgent,
                       "Shell self-test check failed: the Assistant content is an AssistantPanel");
            return false;
        }

        // 대화의 상태가 바뀌어도 메뉴를 다시 등록하지 않는다. 등록하면 에디터의 모든 툴바가 다시
        // 지어지고 열린 메뉴가 닫힌다.
        const uint64 menus = shell_->Menus().Revision();
        const bool passed = CheckAssistantPanel(*service_, *panel, context);
        if (shell_->Menus().Revision() != menus) {
            Log::Error(LogEditorAgent,
                       "Shell self-test check failed: a chat does not change the editor menus");
            return false;
        }

        return passed;
    }

    Result<void> RegisterMenu(ModuleStartContext& context) noexcept {
        auto owner = shell_->Menus().CreateOwner(AgentModuleName, context.Lease());
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        menus_ = Move(owner.Value());
        auto section = shell_->Menus().AddSection(
            menus_, ShellWindowMenuName,
            {.name = AgentWindowSection, .heading = Loc("EditorAgent.Menu.Section", "AI")});
        if (!section) {
            return section;
        }

        return shell_->Menus().AddEntry(
            menus_, ShellWindowMenuName, AgentWindowSection,
            {.kind = MenuEntryKind::Action,
             .name = AssistantPanelId,
             .label = AssistantPanelName,
             .action = {.execute =
                            Delegate<void()>::CreateLambda([this]() noexcept { OpenPanel(); }),
                        .icon = assistant_icons::Assistant,
                        .toolTip = Loc("EditorAgent.Menu.OpenToolTip",
                                       "Ask an AI agent that sees and edits the open level")}});
    }

    Result<void> RegisterAskMenus(ModuleStartContext& context) noexcept {
        return askMenus_.Register(
            shell_->Menus(), AgentModuleName,
            {.askSelection = Delegate<void()>::CreateLambda([this]() noexcept {
                 if (OpenPanel()) {
                     service_->AskAboutSelection();
                 }
             }),
             .askAssets = Delegate<void(Span<const AssetId>)>::CreateLambda(
                 [this](Span<const AssetId> assets) noexcept {
                     if (OpenPanel()) {
                         service_->AskAboutAssets(assets);
                     }
                 }),
             .askLog = Delegate<void(StringView)>::CreateLambda([this](StringView lines) noexcept {
                 if (OpenPanel()) {
                     service_->AskAboutLog(lines);
                 }
             })},
            context.Lease());
    }

    Result<void> RegisterStatus(ModuleStartContext& context) noexcept {
        auto status = UniquePtr<AssistantStatus>::TryMake(
            allocator_, allocator_,
            AssistantStatus::Args{
                .library = service_->Library(),
                .menus = shell_->Menus(),
                .notifications = shell_->Notifications(),
                .toggle = Delegate<void()>::CreateRaw(this, &EditorAgentModule::TogglePanel),
                .open = Delegate<void()>::CreateLambda([this]() noexcept { OpenPanel(); }),
                .isShown = Delegate<bool()>::CreateRaw(service_.Get(),
                                                       &EditorAgentService::IsPanelShown)});
        if (!status) {
            return Result<void>::Failure(status.Error());
        }

        status_ = Move(status.Value());
        return status_->Initialize(context.Lease());
    }

    Result<void> RegisterHelp(ModuleStartContext& context) noexcept {
        auto help = shell_->Extensions().RegisterElementHelp(
            {.owner = AgentModuleName,
             .explain = Delegate<void(const ElementHelpSubject&)>::CreateRaw(
                 this, &EditorAgentModule::Explain),
             .lease = context.Lease()});
        if (!help) {
            return Result<void>::Failure(help.Error());
        }

        help_ = Move(help.Value());
        return Result<void>::Success();
    }

    // 에이전트가 일하는 동안 에디터를 닫거나 프로젝트를 바꾸면 먼저 묻는다. 레벨 저장 물음보다
    // 앞이므로 물음이 뜬 뒤에는 레벨이 바뀌지 않는다.
    Result<void> RegisterExitQuestion(ModuleStartContext& context) noexcept {
        auto exit = shell_->Extensions().RegisterUnsavedWork(
            {.owner = AgentModuleName,
             .question = Delegate<Text()>::CreateRaw(this, &EditorAgentModule::ExitQuestion),
             .save = Delegate<Result<void>()>::CreateLambda([this]() noexcept {
                 service_->Library().StopAll();
                 return Result<void>::Success();
             }),
             .confirm = Loc("EditorAgent.Exit.Stop", "Stop Agent"),
             .title = Loc("EditorAgent.Exit.Title", "The Assistant Is Working"),
             .lease = context.Lease()});
        if (!exit) {
            return Result<void>::Failure(exit.Error());
        }

        exit_ = Move(exit.Value());
        return Result<void>::Success();
    }

    Text ExitQuestion() noexcept {
        const usize working = service_->Library().WorkingCount();
        return working == 0
                   ? Text()
                   : Text::Format(
                         Loc("EditorAgent.Exit.Question",
                             "{Count, plural, one{An agent is} other{# agents are}} still working. "
                             "Stop now? What was already changed stays, and you can continue the "
                             "chat later."),
                         {{"Count", working}});
    }

    void Update() noexcept {
        service_->Update();
        status_->Update();
    }

    void Explain(const ElementHelpSubject& subject) noexcept {
        if (OpenPanel()) {
            service_->AskAbout(subject);
        }
    }

    void TogglePanel() noexcept {
        if (auto toggled = shell_->Extensions().TogglePanel(AssistantPanelId); !toggled) {
            Log::Warning(LogEditorAgent, "The Assistant window could not be opened ({Error})",
                         ErrorCodeName(toggled.Error()));
        }
    }

    bool OpenPanel() noexcept {
        if (auto opened = shell_->Extensions().OpenPanel(AssistantPanelId); !opened) {
            Log::Warning(LogEditorAgent, "The Assistant window could not be opened ({Error})",
                         ErrorCodeName(opened.Error()));
            return false;
        }

        return true;
    }

    SystemAllocator allocator_;
    EditorShell* shell_ = nullptr;
    UniquePtr<EditorAgentService> service_;
    UniquePtr<AssistantStatus> status_;
    AssistantAskMenus askMenus_{allocator_};
    ShellExtensionToken exit_;
    ShellExtensionToken help_;
    ShellExtensionToken frames_;
    ShellExtensionToken panel_;
    MenuOwnerToken menus_;
};

} // namespace

} // namespace rocks::editor

ROCKS_IMPLEMENT_MODULE(rocks::editor::EditorAgentModule, EditorAgent)

#else

// 에디터 데이터가 없는 빌드의 진입점이다(연결을 받지 않는다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, EditorAgent)

#endif // ROCKS_WITH_EDITOR_DATA
