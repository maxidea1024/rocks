#include "EditorAgentService.h"

#include "EditorAgentLog.h"

#include <Core/CompanionProgram.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <ModuleLoader/HostServices.h>
#include <PlatformWindow/Window.h>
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
constexpr StringView PluginName = "EditorAgent";

} // namespace

EditorAgentService::EditorAgentService(Allocator& allocator, ShellExtensions& extensions,
                                       const HostServices& services) noexcept
    : allocator_(allocator), extensions_(extensions), services_(services), tools_(allocator),
      protocol_(allocator, tools_), server_(allocator, &platform::WakeMessageWait) {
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

void EditorAgentService::Detach() noexcept {
    server_.Close();
    tools_.SetEditor({});
    started_ = false;
}

} // namespace rocks::editor
