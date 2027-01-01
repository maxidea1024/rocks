#include "EditorAgentService.h"

#include "AgentChatClock.h"
#include "AgentChatProcess.h"
#include "AgentChatScriptLink.h"
#include "AssistantPanel.h"
#include "AssistantPanelId.h"
#include "EditorAgentLog.h"

#include <Core/CompanionProgram.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <ModuleLoader/HostServices.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>
#include <Projects/EngineDirectory.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks::editor {

namespace {

// 에이전트가 읽을 로그를 들고 있는 수다.
constexpr usize KeptLogEntries = 1000;
// 한 프레임에 처리하는 메시지 수다. 남은 것은 다음 프레임에 잇는다.
constexpr usize MaxMessagesPerFrame = 8;
// 에이전트가 띄우는 연결 프로그램이다(Programs/RocksAgent).
constexpr StringView BridgeProgram = "RocksAgent";
constexpr usize MaxProgramPathBytes = 1024;
constexpr usize MaxDirectoryBytes = 4096;
constexpr StringView PluginName = "EditorAgent";
// 사용자 데이터 폴더 아래 대화를 두는 곳이다.
constexpr StringView ChatFolder = "/RocksStrata/Assistant";

} // namespace

EditorAgentService::EditorAgentService(Allocator& allocator, ShellExtensions& extensions,
                                       const HostServices& services) noexcept
    : allocator_(allocator), extensions_(extensions), services_(services), preferences_(allocator),
      agents_(allocator), disk_(allocator, platform::PhysicalFileSystem()),
      store_(allocator, disk_),
      library_(allocator, store_,
               {.makeLink =
                    AgentChatSessionHooks::MakeLink::CreateRaw(this, &EditorAgentService::MakeLink),
                .prepare = AgentChatSessionHooks::Prepare::CreateRaw(
                    this, &EditorAgentService::PrepareChat)}),
      painter_(allocator, extensions), tools_(allocator), objects_(allocator, disk_, tools_.Ids()),
      host_(allocator, tools_, library_), protocol_(allocator, host_),
      server_(allocator, &platform::WakeMessageWait), project_(allocator) {
    auto log = RingLogSink::Create(allocator, KeptLogEntries);
    LogSystem* const logs = LogSystem::Installed();
    // 로그를 듣지 못해도 나머지 도구는 쓴다.
    if (log && logs != nullptr && logs->AddSink(*log.Value())) {
        log_ = Move(log.Value());
    }
}

EditorAgentService::~EditorAgentService() noexcept {
    Detach();
    if (log_) {
        // 뺄 수 없으면(출력 스레드가 멈췄다) 부순 sink가 불리지 않도록 그대로 둔다.
        if (LogSystem* logs = LogSystem::Installed(); logs != nullptr) {
            static_cast<void>(logs->RemoveSink(*log_));
        }
    }
}

bool EditorAgentService::IsTurnedOffByProject() const noexcept {
    const auto* plugins = services_.Find<ProjectPluginSet>();
    if (plugins == nullptr || plugins->Catalog().Find(PluginName) == IndexNone) {
        return false;
    }

    for (usize index = 0; index < plugins->Count(); ++index) {
        if (plugins->At(index).Name() == PluginName) {
            return false;
        }
    }

    return true;
}

void EditorAgentService::Start() noexcept {
    started_ = true;
    // 에디터 실행 파일은 여러 프로젝트가 함께 쓰므로 모듈은 실려 있어도 프로젝트가 끌 수 있다.
    if (IsTurnedOffByProject()) {
        Log::Info(LogEditorAgent, "The project turns the {Plugin} plugin off", PluginName);
        return;
    }

    if (auto opened = server_.Open(); !opened) {
        Log::Warning(LogEditorAgent, "AI agents cannot connect to this editor ({Error})",
                     ErrorCodeName(opened.Error()));
        return;
    }

    char program[MaxProgramPathBytes];
    if (FindCompanionProgram(BridgeProgram, program, sizeof(program))) {
        Log::Info(LogEditorAgent, "AI agents can connect: add {Program} as a stdio MCP server",
                  StringView(program));
    } else {
        Log::Info(LogEditorAgent, "AI agents can connect once the {Program} program is built",
                  BridgeProgram);
    }
}

void EditorAgentService::Update() noexcept {
    const PanelServices* services = extensions_.Services();
    if (services == nullptr) {
        return;
    }

    if (!started_) {
        Start();
    }

    preferences_.Update(services->settings);
    static_cast<void>(agents_.Update(services->settings));
    FollowProject();
    if (agentsRevision_ != agents_.Revision()) {
        agentsRevision_ = agents_.Revision();
        library_.SetAgents(agents_.Agents());
        library_.SetAgent(agents_.Chosen());
    }

    library_.SetDefaultMode(preferences_.DefaultMode());
    painter_.SetShell(services->scenes, services->renderer, services->tryout);
    tools_.SetEditor({.levels = services->levels,
                      .assets = services->assets,
                      .types = services->types,
                      .tryout = services->tryout,
                      .log = log_.Get(),
                      .painter = &painter_});
    library_.SetWatched(IsPanelShown());
    AnswerAgents();
    library_.Update();
    const uint64 now = AgentChatClock::System().milliseconds();
    host_.Update(now);
    objects_.Update(now);
    SendFinished();
    if (ErrorCode error = ErrorCode::None; disk_.TakeFailure(error) && !diskNoted_) {
        diskNoted_ = true;
        tellsUnsaved_ = true;
        Log::Error(LogEditorAgent,
                   "The chats could not be saved ({Error}). They are kept until the editor closes.",
                   ErrorCodeName(error));
    }

    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        if (tellsUnsaved_) {
            tellsUnsaved_ = false;
            panel->TellUnsaved();
        }

        panel->Refresh();
    }
}

bool EditorAgentService::NeedsFrames() const noexcept {
    if (server_.HasEvents() || library_.NeedsUpdate() || host_.NeedsUpdate() ||
        objects_.NeedsUpdate()) {
        return true;
    }

    const SharedPtr<AssistantPanel> panel = panel_.Lock();
    return panel && panel->NeedsRefresh();
}

Result<void> EditorAgentService::ProjectDirectory(String& out) const noexcept {
    const PanelServices* services = extensions_.Services();
    if (services != nullptr && services->assets != nullptr && !services->assets->IsEngineOnly()) {
        return out.TryAssign(services->assets->Layout().Root());
    }

    char engine[MaxDirectoryBytes];
    const auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    return found ? out.TryAssign(StringView(engine, found.Value()))
                 : Result<void>::Failure(found.Error());
}

void EditorAgentService::FollowProject() noexcept {
    String project(allocator_);
    if (!ProjectDirectory(project) || project.IsEmpty() || project.View() == project_.View()) {
        return;
    }

    char data[MaxDirectoryBytes];
    usize bytes = 0;
    StringBuilder<512> root(allocator_);
    if (const auto status = platform::GetStandardDirectory(platform::StandardDirectory::UserData,
                                                           data, sizeof(data), bytes);
        status) {
        root.Append(StringView(data, bytes)).Append(ChatFolder);
        if (auto opened = store_.Open(root.View(), project.View()); !opened) {
            Log::Error(LogEditorAgent, "The chat folder could not be opened ({Error})",
                       ErrorCodeName(opened.Error()));
        }
    } else {
        Log::Warning(LogEditorAgent, "There is no user data folder; chats are not saved");
    }

    project_ = Move(project);
    diskNoted_ = false;
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->ForgetChats();
    }

    objects_.Open(store_.ProjectFolder());
    library_.Load();
    // 목록을 읽은 뒤 에이전트를 다시 견준다.
    agentsRevision_ = 0;
}

void EditorAgentService::SendAnswer(uint64 connection, StringView answer) noexcept {
    if (auto sent = server_.Send(connection, answer); !sent) {
        Log::Warning(LogEditorAgent, "The answer to agent {Agent} could not be sent ({Error})",
                     connection, ErrorCodeName(sent.Error()));
    }
}

void EditorAgentService::AnswerAgents() noexcept {
    AgentEvent event(allocator_);
    for (usize taken = 0; taken < MaxMessagesPerFrame && server_.TryTake(event); ++taken) {
        if (event.kind == AgentEventKind::Disconnected) {
            protocol_.Forget(event.connection);
            host_.Forget(event.connection);
            continue;
        }

        StringBuilder<4096> answer(allocator_);
        const AgentProtocol::Outcome outcome =
            protocol_.Handle(event.connection, event.message.View(), answer);
        // 대화의 연결은 첫 줄에서 제 대화를 말하므로 그 뒤에 센다.
        if (outcome == AgentProtocol::Outcome::Refused || !host_.Admit(event.connection)) {
            Log::Warning(LogEditorAgent, "Agent {Agent} was turned away", event.connection);
            server_.Disconnect(event.connection);
        } else if (outcome == AgentProtocol::Outcome::Answered) {
            SendAnswer(event.connection, answer.View());
        }
    }
}

void EditorAgentService::SendFinished() noexcept {
    for (const AgentFinishedCall& call : host_.Finished()) {
        uint64 connection = 0;
        StringBuilder<4096> answer(allocator_);
        if (protocol_.Finish(call, connection, answer)) {
            SendAnswer(connection, answer.View());
        }
    }

    host_.ClearFinished();
}

void EditorAgentService::Rehearse(const AgentChatScript* script) noexcept {
    library_.EndAll();
    // 되돌아갈 때도 대본을 쓰던 대화를 여기서 모두 부순다.
    script_ = script;
    store_.Close();
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->ForgetChats();
    }

    library_.Load();
    agentsRevision_ = 0;
    if (script == nullptr) {
        objects_.Save();
        project_.Clear();
    }
}

Result<UniquePtr<AgentChatLink>> EditorAgentService::MakeLink() noexcept {
    if (script_ != nullptr) {
        auto script = UniquePtr<AgentChatScriptLink>::TryMake(allocator_, allocator_, *script_);
        return script ? Result<UniquePtr<AgentChatLink>>::Success(Move(script.Value()))
                      : Result<UniquePtr<AgentChatLink>>::Failure(script.Error());
    }

    auto made =
        UniquePtr<AgentChatProcess>::TryMake(allocator_, allocator_, &platform::WakeMessageWait);
    return made ? Result<UniquePtr<AgentChatLink>>::Success(Move(made.Value()))
                : Result<UniquePtr<AgentChatLink>>::Failure(made.Error());
}

AgentChatProblem EditorAgentService::BuildCommand(const AgentChatRecord& record,
                                                  AgentChatCommand& command) noexcept {
    char bridge[MaxProgramPathBytes];
    if (!FindCompanionProgram(BridgeProgram, bridge, sizeof(bridge))) {
        return AgentChatProblem::BridgeMissing;
    }

    String directory(allocator_);
    AgentChatProgramPlaces places(allocator_);
    Result<void> built = ProjectDirectory(directory);
    if (built) {
        built = places.ReadFromSystem();
    }

    if (built) {
        built = BuildAgentChatCommand({.commandLine = record.command.View(),
                                       .bridge = StringView(bridge),
                                       .directory = directory.View(),
                                       .instructions = preferences_.ExtraInstructions(),
                                       .editorProcess = platform::CurrentProcessId(),
                                       .levelOnly = preferences_.LevelToolsOnly()},
                                      places, command);
    }

    if (!built && built.Error() == ErrorCode::NotFound) {
        return AgentChatProblem::NotInstalled;
    }

    if (!built) {
        Log::Error(LogEditorAgent, "The command of the agent {Agent} could not be made ({Error})",
                   record.agent.View(), ErrorCodeName(built.Error()));
        return AgentChatProblem::Failed;
    }

    return AgentChatProblem::None;
}

AgentChatProblem EditorAgentService::PrepareChat(const AgentChatRecord& record,
                                                 AgentChatCommand& command) noexcept {
    if (script_ != nullptr) {
        command.acp = false;
        return AgentChatProblem::None;
    }

    if (IsTurnedOffByProject()) {
        return AgentChatProblem::TurnedOff;
    }

    if (extensions_.Services() == nullptr || !server_.IsOpen()) {
        return AgentChatProblem::NotListening;
    }

    const AgentChatProblem problem = BuildCommand(record, command);
    return problem == AgentChatProblem::None && !preferences_.Allows(command, record.command.View())
               ? AgentChatProblem::NotAllowed
               : problem;
}

void EditorAgentService::AllowProgram() noexcept {
    const AgentChatSession* chat = library_.Current();
    AgentChatCommand command(allocator_);
    // 토큰은 띄울 때 새로 만든다. 여기서는 어떤 프로그램인지만 본다.
    // 카드를 보인 뒤에 프로그램의 자리가 바뀌었으면 허락하지 않는다. 다음에 띄울 때 다시 묻는다.
    if (chat != nullptr && chat->Chat() != nullptr && command.token.TryAssign("0") &&
        BuildCommand(chat->Record(), command) == AgentChatProblem::None &&
        command.shown.View() == chat->Chat()->ProgramShown()) {
        preferences_.Allow(command, chat->Record().command.View());
    }
}

bool EditorAgentService::FindProgram(const AgentChatAgent& agent, String& program) const noexcept {
    String directory(allocator_);
    AgentChatProgramPlaces places(allocator_);
    return ProjectDirectory(directory) && places.ReadFromSystem() &&
           FindAgentOfCommandLine(agent.command.View(), directory.View(), places, program);
}

Result<SharedPtr<ui::Element>> EditorAgentService::MakePanel(const PanelContext& context) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!context.shaper) {
        Log::Error(LogEditorAgent, "The Assistant window needs the shell text shaper");
        return Made::Failure(ErrorCode::NotReady);
    }

    auto panel = SharedPtr<AssistantPanel>::TryMake(
        context.allocator, context,
        AssistantPanel::Args{.service = *this,
                             .library = library_,
                             .agents = agents_,
                             .preferences = preferences_,
                             .tools = tools_,
                             .painter = painter_,
                             .extensions = extensions_,
                             .log = log_.Get(),
                             .platform = {.readClipboardText = &platform::ReadClipboardText,
                                          .writeClipboardText = &platform::WriteClipboardText},
                             .hasClipboardImage = &platform::HasClipboardImage,
                             .readClipboardImage = &platform::ReadClipboardImage});
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogEditorAgent, "The Assistant window could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Made::Failure(ready.Error());
    }

    panel_ = WeakPtr<AssistantPanel>(panel.Value());
    return Made::Success(panel.Value());
}

bool EditorAgentService::IsPanelShown() const noexcept {
    return extensions_.IsPanelShown(AssistantPanelId);
}

void EditorAgentService::AskAbout(const ElementHelpSubject& subject) noexcept {
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->AskAbout(subject);
    }
}

void EditorAgentService::AskAboutSelection() noexcept {
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->AskAboutSelection();
    }
}

void EditorAgentService::AskAboutAssets(Span<const AssetId> assets) noexcept {
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->AskAboutAssets(assets);
    }
}

void EditorAgentService::AskAboutLog(StringView lines) noexcept {
    if (const SharedPtr<AssistantPanel> panel = panel_.Lock(); panel) {
        panel->AskAboutLog(lines);
    }
}

void EditorAgentService::Detach() noexcept {
    library_.EndAll();
    host_.ClearFinished();
    objects_.Save();
    server_.Close();
    tools_.SetEditor({});
    painter_.SetShell(nullptr, nullptr, nullptr);
    started_ = false;
}

} // namespace rocks::editor
