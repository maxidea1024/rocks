#include "EditorAgentService.h"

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

} // namespace

EditorAgentService::EditorAgentService(Allocator& allocator, ShellExtensions& extensions,
                                       const HostServices& services) noexcept
    : allocator_(allocator), extensions_(extensions), services_(services), tools_(allocator),
      protocol_(allocator, tools_), server_(allocator, &platform::WakeMessageWait),
      agents_(allocator), chatProgram_(allocator, &platform::WakeMessageWait),
      chat_(allocator, chatProgram_,
            AgentChat::Prepare::CreateRaw(this, &EditorAgentService::PrepareChat)) {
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

    AnswerAgents();
    if (agents_.Update(services->settings)) {
        // 다른 에이전트는 앞 대화를 모른다.
        chat_.Clear();
    }

    chat_.Update();
    if (const SharedPtr<AgentChatPanel> panel = panel_.Lock(); panel) {
        panel->Refresh();
    }
}

bool EditorAgentService::NeedsFrames() const noexcept {
    if (server_.HasEvents() || chatProgram_.HasEvents()) {
        return true;
    }

    const SharedPtr<AgentChatPanel> panel = panel_.Lock();
    return panel && panel->NeedsRefresh();
}

void EditorAgentService::AnswerAgents() noexcept {
    const PanelServices* services = extensions_.Services();
    if (!server_.HasEvents()) {
        return;
    }

    tools_.SetEditor({.levels = services->levels,
                      .assets = services->assets,
                      .types = services->types,
                      .tryout = services->tryout,
                      .log = log_.Get()});
    AgentEvent event(allocator_);
    for (usize taken = 0; taken < MaxMessagesPerFrame && server_.TryTake(event); ++taken) {
        if (event.kind == AgentEventKind::Disconnected) {
            tools_.Forget(event.connection);
            continue;
        }

        StringBuilder<4096> answer(allocator_);
        if (!protocol_.Handle(event.connection, event.message.View(), answer)) {
            continue;
        }

        if (auto sent = server_.Send(event.connection, answer.View()); !sent) {
            Log::Warning(LogEditorAgent, "The answer to agent {Agent} could not be sent ({Error})",
                         event.connection, ErrorCodeName(sent.Error()));
        }
    }
}

AgentChatProblem EditorAgentService::PrepareChat(StringView session,
                                                 AgentChatCommand& command) noexcept {
    if (IsTurnedOffByProject()) {
        return AgentChatProblem::TurnedOff;
    }

    const PanelServices* services = extensions_.Services();
    if (services == nullptr || !server_.IsOpen()) {
        return AgentChatProblem::NotListening;
    }

    char bridge[MaxProgramPathBytes];
    if (!FindCompanionProgram(BridgeProgram, bridge, sizeof(bridge))) {
        return AgentChatProblem::BridgeMissing;
    }

    // 프로젝트를 열지 않았으면 엔진 폴더에서 돈다.
    char engine[MaxDirectoryBytes];
    StringView directory;
    if (services->assets != nullptr && !services->assets->IsEngineOnly()) {
        directory = services->assets->Layout().Root();
    } else if (const auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine))); found) {
        directory = StringView(engine, found.Value());
    }

    const StringView commandLine = agents_.Chosen().command.View();
    char claude[MaxProgramPathBytes] = {};
    const bool known = commandLine.IsEmpty() && FindAgentChatProgram(claude, sizeof(claude));
    const auto built = BuildAgentChatCommand({.commandLine = commandLine,
                                              .claude = known ? StringView(claude) : StringView(),
                                              .bridge = StringView(bridge),
                                              .directory = directory,
                                              .editorProcess = platform::CurrentProcessId(),
                                              .session = session},
                                             command);
    if (!built) {
        Log::Error(LogEditorAgent, "The command of the agent {Agent} could not be made ({Error})",
                   agents_.Chosen().name.View(), ErrorCodeName(built.Error()));
        return AgentChatProblem::Failed;
    }

    return AgentChatProblem::None;
}

Result<SharedPtr<ui::Element>> EditorAgentService::MakePanel(const PanelContext& context) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (!context.shaper) {
        Log::Error(LogEditorAgent, "The AI Agent panel needs the shell text shaper");
        return Made::Failure(ErrorCode::NotReady);
    }

    const ui::Platform platform{.readClipboardText = &platform::ReadClipboardText,
                                .writeClipboardText = &platform::WriteClipboardText};
    auto panel = SharedPtr<AgentChatPanel>::TryMake(context.allocator, context.allocator,
                                                    context.shaper, platform, chat_, agents_);
    if (!panel) {
        return Made::Failure(panel.Error());
    }

    if (auto ready = panel.Value()->Initialize(); !ready) {
        Log::Error(LogEditorAgent, "The AI Agent panel could not be built ({Error})",
                   ErrorCodeName(ready.Error()));
        return Made::Failure(ready.Error());
    }

    panel_ = WeakPtr<AgentChatPanel>(panel.Value());
    return Made::Success(panel.Value());
}

void EditorAgentService::Detach() noexcept {
    chat_.EndNow();
    server_.Close();
    tools_.SetEditor({});
    started_ = false;
}

} // namespace rocks::editor
