#include <Base/Compiler.h>
#include <DedicatedServer/DedicatedServerHost.h>

#include "DedicatedServerLog.h"

#include <Base/InitializerList.h>
#include <Base/PlacementNew.h>
#include <Config/ConfigContext.h>
#include <Core/Text/String.h>
#include <DedicatedServer/ServerLoop.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameStartConfig.h>
#include <HostConfig/HostSettings.h>
#include <Localization/TextContext.h>
#include <LogHost/LogHost.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <NetDiagnostics/NetMetricsWriter.h>
#include <NetGame/NetGameSettings.h>
#include <NetGame/NetInstanceSubsystem.h>
#include <NetSession/NetSessionSettings.h>
#include <Platform/StandardStream.h>
#include <Projects/EngineDirectory.h>
#include <Projects/ProjectLocation.h>
#include <Projects/ProjectPluginSet.h>
#include <TraceCapture/TraceLogSink.h>
#include <TraceCapture/TraceSession.h>
#include <TraceControl/TraceController.h>
#include <TraceControl/TraceSettings.generated.h>

namespace rocks {
namespace {

static_assert(net::NetMinTickRate == ServerLoopDesc::MinTickRate &&
              net::NetMaxTickRate == ServerLoopDesc::MaxTickRate);

constexpr int ServerExitOk = 0;
constexpr int ServerExitFailed = 1;
constexpr int ServerExitUsage = 2;

// 엔진을 멈춘 뒤 trace sink를 빼기 전에 로그 출력 스레드를 기다리는 상한이다.
constexpr uint32 ServerTraceFlushTimeoutMs = 2'000;
constexpr usize ServerPathBytes = 4'096;
constexpr StringView ServerTagFolder = "Config/Tags";

#if ROCKS_WITH_NET_BOTS
#define ROCKS_NET_BOTS_USAGE "[--net-bots <count>] "
#else
#define ROCKS_NET_BOTS_USAGE ""
#endif

// 부트가 찾은 폴더다. 프로젝트가 없으면 projectDirectory가 비어 있다.
struct ServerDirectories {
    explicit ServerDirectories(Allocator& allocator) noexcept
        : engine(allocator), project(allocator), projectName(allocator) {
    }

    String engine;
    String project;
    String projectName;
};

struct ServerRun {
    launch::ApplicationContext& context;
    const DedicatedServerDesc& desc;
    const DedicatedServerArguments& arguments;
    const ServerDirectories& directories;
    config::ConfigContext& settings;
    // 프로젝트가 켠 플러그인이다(해석을 마쳤다).
    ProjectPluginSet& plugins;
};

// 정적 저장소에 두는 부트 객체다. 멈춘 로그 출력 스레드를 포기하면 그 스레드가 아직 쓰므로
// 파괴하지 않고 놓을 수 있어야 한다(Abandon). 서버 부트는 프로세스에 한 번이다.
template <class T>
class ServerBootObject {
public:
    explicit ServerBootObject(Allocator& allocator) noexcept {
        alignas(T) static unsigned char storage[sizeof(T)];
        value_ = ::new (storage) T(allocator);
    }

    ServerBootObject(const ServerBootObject&) = delete;
    ServerBootObject& operator=(const ServerBootObject&) = delete;

    ~ServerBootObject() {
        if (value_ != nullptr) {
            value_->~T();
        }
    }

    void Abandon() noexcept {
        value_ = nullptr;
    }

    T* operator->() const noexcept {
        return value_;
    }

private:
    T* value_ = nullptr;
};

Result<void> FindServerDirectories(ServerDirectories& directories) noexcept {
    char engine[ServerPathBytes] = {};
    if (auto found = FindEngineDirectory(Span<char>(engine)); found) {
        if (auto assigned = directories.engine.TryAssign(StringView(engine, found.Value()));
            !assigned) {
            return assigned;
        }
    } else {
        Log::Warning(LogDedicatedServer,
                     "The engine directory was not found; settings start from code defaults: "
                     "{Error}",
                     ErrorCodeName(found.Error()));
    }

    auto project = FindProjectDirectory(directories.project, directories.projectName);
    if (!project) {
        directories.project.Clear();
        directories.projectName.Clear();
        if (project.Error() == ErrorCode::OutOfMemory) {
            return project;
        }

        // 프로젝트 밖에서 도는 서버(엔진 샘플)는 엔진 설정만 쓴다. 서비스 계정이 위쪽 폴더를 읽지
        // 못하는 기계에서도 그렇게 시작하고 이유를 남긴다.
        if (project.Error() != ErrorCode::NotFound) {
            Log::Warning(LogDedicatedServer,
                         "The project directory could not be searched; only engine settings are "
                         "used: {Error}",
                         ErrorCodeName(project.Error()));
        }
    }

    return Result<void>::Success();
}

// root가 비어 있지 않으면 그 태그 폴더를 folders에 더한다.
Result<void> AppendTagFolder(Allocator& allocator, StringView root,
                             Array<String>& folders) noexcept {
    if (root.IsEmpty()) {
        return Result<void>::Success();
    }

    String base(allocator);
    if (auto assigned = base.TryAssign(root); !assigned) {
        return assigned;
    }

    auto joined = base / ServerTagFolder;
    return joined ? folders.TryPushBack(Move(joined.Value()))
                  : Result<void>::Failure(joined.Error());
}

// 태그 폴더를 엔진, 프로젝트, 켜진 플러그인 순서로 folders에 모은다.
Result<void> CollectTagFolders(Allocator& allocator, const ServerDirectories& directories,
                               Span<const StringView> plugins, Array<String>& folders) noexcept {
    if (auto added = AppendTagFolder(allocator, directories.engine.View(), folders); !added) {
        return added;
    }

    if (auto added = AppendTagFolder(allocator, directories.project.View(), folders); !added) {
        return added;
    }

    for (const StringView plugin : plugins) {
        if (auto added = AppendTagFolder(allocator, plugin, folders); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

template <class Service>
void RegisterServerService(HostServices& services, Service& service) noexcept {
    if (auto registered = services.Register(service); !registered) {
        Log::Warning(LogDedicatedServer, "Host service {Service} could not be registered: {Error}",
                     StringView(HostServiceTraits<Service>::Key().name),
                     ErrorCodeName(registered.Error()));
    }
}

int FailServerStage(StringView stage, ErrorCode error) noexcept {
    Log::Error(LogDedicatedServer, "The server could not start: {Stage} failed: {Error}", stage,
               ErrorCodeName(error));
    return ServerExitFailed;
}

net::NetTickStats ReadLoopStats(void* context) noexcept {
    const ServerLoopStats& stats = static_cast<const ServerLoop*>(context)->Stats();
    return {.droppedTicks = stats.droppedTicks,
            .overrunTicks = stats.overrunTicks,
            .lastTickNs = stats.lastTickNanoseconds,
            .measuredHz = stats.measuredTickRate};
}

// 루프가 잰 값을 net.tick.* 통계로 낸다. 네트워크 Subsystem을 뺀 게임이면 아무 일도 없다.
void PublishLoopStats(GameInstanceClient& client, ServerLoop& loop) noexcept {
    auto published = client.WithInstance([&loop](GameInstance& game) noexcept {
        if (auto* network = game.GetSubsystem<net::NetInstanceSubsystem>()) {
            network->Host().SetTickStatsSource(&ReadLoopStats, &loop);
        }
    });
    (void)published;
}

// 서버의 소켓이 죽어 엔진이 끝났으면 그 오류다. 엔진을 정리하기 전에 부른다.
ErrorCode ReadServerFailure(GameInstanceClient& client) noexcept {
    ErrorCode failure = ErrorCode::None;
    auto read = client.WithInstance([&failure](GameInstance& game) noexcept {
        if (auto* network = game.GetSubsystem<net::NetInstanceSubsystem>()) {
            failure = network->Host().ServerFailure();
        }
    });
    (void)read;
    return failure;
}

// 엔진을 만들어 끝까지 돌린다. 모듈의 호스트 단계가 시작해 있어야 한다.
int RunServerEngine(const ServerRun& run) noexcept {
    Allocator& allocator = run.context.DefaultAllocator();
    Array<StringView> pluginDirectories(allocator);
    if (auto listed = run.plugins.AppendDirectories(pluginDirectories); !listed) {
        return FailServerStage("listing the plugin folders", listed.Error());
    }

    GameStartConfig start(allocator);
    // 실패는 BuildGameStartConfig가 기록한다.
    if (!BuildGameStartConfig({.settings = &run.settings,
                               .netMode = NetMode::DedicatedServer,
                               .engineDirectory = run.directories.engine.View(),
                               .projectDirectory = run.directories.project.View(),
                               .pluginDirectories = pluginDirectories.View()},
                              start)) {
        return ServerExitFailed;
    }

    ServerLoop loop;
    ServerLoopDesc loopDesc;
    loopDesc.tickRate = net::NetTickRateSetting();
    if (run.arguments.exitsOnInputEnd) {
        loopDesc.isExitRequested = &IsExitRequestedOrInputEnded;
    }

    if (auto ready = loop.TryInitialize(loopDesc); !ready) {
        return FailServerStage("the frame loop", ready.Error());
    }

    Array<String> tagFolders(allocator);
    Array<StringView> tagFolderViews(allocator);
    if (auto collected =
            CollectTagFolders(allocator, run.directories, pluginDirectories.View(), tagFolders);
        !collected) {
        return FailServerStage("listing the tag folders", collected.Error());
    }

    for (const String& folder : tagFolders) {
        if (auto pushed = tagFolderViews.TryPushBack(folder.View()); !pushed) {
            return FailServerStage("listing the tag folders", pushed.Error());
        }
    }

    EngineConfig config;
    if (run.desc.configureGame != nullptr) {
        if (auto configured = run.desc.configureGame(start.Game(), run.desc.configureContext);
            !configured) {
            return FailServerStage("configuring the game", configured.Error());
        }
    }

    // 게임이 고친 뒤에 맞춘다(tick 간격은 루프가 정한다).
    loop.Configure(config, start.Game().timeStep);
    GameInstanceClient client(allocator, start.Game());
    config.client = &client;
    config.modules = &run.context.Modules();
    config.settings = &run.settings;
    config.maxFrames = run.arguments.frames;
    config.subsystems = run.desc.engineSubsystems;
    config.moduleSubsystems = start.Game().moduleSubsystems;
    config.registerModuleTypes = run.desc.registerModuleTypes;
    config.registerTypes = run.desc.registerTypes;
    config.tagDirectories = tagFolderViews.View();
    Engine engine(allocator);
    // 엔진의 실패는 엔진이 기록한다.
    if (!engine.Initialize(config)) {
        return ServerExitFailed;
    }

    PublishLoopStats(client, loop);
    Log::Info(LogDedicatedServer, "{Server} is running map {Map} at {TickRate} ticks per second",
              StringView(run.desc.name), start.Game().defaultMap.name, loop.TickRate());
    const bool ran = static_cast<bool>(engine.Run());
    // 종료 코드가 0이면 운영 도구가 서버를 다시 띄우지 않는다.
    const bool served = ReadServerFailure(client) == ErrorCode::None;
    const bool closed = static_cast<bool>(engine.Shutdown());
    const ServerLoopStats& stats = loop.Stats();
    Log::Info(LogDedicatedServer,
              "{Server} stopped after {Ticks} ticks: {Dropped} dropped, {Overruns} over budget, "
              "slowest {Milliseconds:.2f} ms",
              StringView(run.desc.name), stats.ticks, stats.droppedTicks, stats.overrunTicks,
              static_cast<double>(stats.maxTickNanoseconds) * 1.0e-6);
    return ran && served && closed ? ServerExitOk : ServerExitFailed;
}

// 프로젝트가 켠 플러그인을 서버 문맥으로 해석한다. 프로젝트가 없으면 빈 목록이다. 실패는
// 기록한다(깨진 기술자로 일부 플러그인만 켜진 서버를 돌리지 않는다).
bool ResolveServerPlugins(const ServerDirectories& directories,
                          ProjectPluginSet& plugins) noexcept {
    Result<void> ready = plugins.Load(directories.project.View(), directories.engine.View());
    if (ready) {
        ready = plugins.Resolve(MakePluginContext(DescriptorTargetType::Server));
    }

    if (!ready) {
        Log::Error(LogDedicatedServer, "The plugins of the project could not be resolved: {Reason}",
                   plugins.ErrorText());
    }

    return ready.IsOk();
}

// 호스트 단계 모듈을 시작하고 엔진을 돌린 뒤 내린다. 로그가 설치돼 있어야 한다.
int RunServerModules(const ServerRun& run, LogSystem& logs, TraceSession& trace) noexcept {
    ModuleLoader& modules = run.context.Modules();
    HostServices& services = modules.Services();
    RegisterServerService(services, logs);
    RegisterServerService(services, run.settings);
    RegisterServerService(services, run.plugins);
    if (trace.IsRunning()) {
        RegisterServerService(services, trace);
    }

    int exitCode = ServerExitFailed;
    if (const ModuleLoadReport report = modules.StartPhase(LoadingPhase::PostConfigInit);
        report.IsOk()) {
        exitCode = RunServerEngine(run);
    } else {
        Log::Error(LogDedicatedServer,
                   "Host module {Module} failed to start ({Code}) at {Stage}: {Message}",
                   StringView(report.failed), ModuleLoadCodeName(report.code),
                   StringView(report.stage), StringView(report.message));
    }

    // 호스트 묶음은 trace와 로그가 아직 살아 있을 때 내린다(Docs/Design/ModuleLoader 3.7절).
    modules.ShutdownGroup(ModuleGroup::Host);
    (void)services.Unregister(trace);
    (void)services.Unregister(run.plugins);
    (void)services.Unregister(run.settings);
    (void)services.Unregister(logs);
    return exitCode;
}

// trace 세션을 연 채로 나머지를 돌린다. 세션을 열지 못해도 서버는 돈다.
int RunServerWithTrace(const ServerRun& run, LogSystem& logs) noexcept {
    Allocator& allocator = run.context.DefaultAllocator();
    TraceSession trace;
    auto capture = trace_control::ReadTraceCaptureSettings(run.settings);
    const TraceSessionSettings traceSettings = trace_control::MakeTraceSessionSettings(
        capture ? capture.Value() : trace_control::TraceCaptureSettings{}, allocator);
    if (auto started = trace.Start(traceSettings); !started) {
        Log::Warning(LogDedicatedServer, "Trace capture could not start: {Error}",
                     ErrorCodeName(started.Error()));
    }

    TraceLogSink traceLog;
    const bool traceLogAdded = trace.IsRunning() && logs.AddSink(traceLog);
    int exitCode = ServerExitFailed;
    {
        trace_control::TraceController control(allocator, trace, run.settings);
        if (trace.IsRunning()) {
            (void)control.RegisterConsoleCommands();
            (void)control.ApplyCommandLine(run.context.Arguments());
        }

        exitCode = RunServerModules(run, logs, trace);
        // 출력 스레드에 남은 기록이 trace에 닿게 한 뒤 sink를 뺀다.
        if (traceLogAdded) {
            (void)logs.Flush(ServerTraceFlushTimeoutMs);
            (void)logs.RemoveSink(traceLog);
        }
    }

    trace.Stop();
    return exitCode;
}

} // namespace

int RunDedicatedServer(launch::ApplicationContext& context,
                       const DedicatedServerDesc& desc) noexcept {
    Allocator& allocator = context.DefaultAllocator();
    if (desc.name == nullptr) {
        return FailServerStage("reading the server description", ErrorCode::InvalidArgument);
    }

    StringView rejected;
    auto arguments = ParseDedicatedServerArguments(context.Arguments(), rejected);
    if (!arguments) {
        Log::Error(LogDedicatedServer,
                   "Unknown or incomplete argument {Argument}. Usage: {Server} [--frames N] "
                   "[--config <file>] [--net-metrics-file <file>] [--net-levels-file "
                   "<file>] " ROCKS_NET_BOTS_USAGE
                   "[--exit-on-input-end] [--set=<target>=<value>]... "
                   "[--device-profile=<name>] [--trace=<channels>]",
                   rejected, StringView(desc.name));
        return ServerExitUsage;
    }

    if (arguments.Value().exitsOnInputEnd && !platform::IsStandardInputPipe()) {
        // 파일과 null 장치는 바로 끝이라 뜨자마자 끝난다.
        Log::Error(LogDedicatedServer,
                   "--exit-on-input-end needs a pipe as the standard input of {Server}",
                   StringView(desc.name));
        return ServerExitUsage;
    }

    ServerDirectories directories(allocator);
    if (auto found = FindServerDirectories(directories); !found) {
        return FailServerStage("finding the project", found.Error());
    }

    HostSettingsOptions boot;
    // 사용자 층은 읽지 않는다. 서버의 설정이 실행한 계정에 따라 달라지면 안 된다.
    boot.mode = config::ConfigMode::Sealed;
    boot.modules = &context.Modules();
    boot.engineDir = directories.engine.View();
    boot.projectDir = directories.project.View();
    boot.projectName = directories.projectName.View();
    // LogHost가 설정 문맥보다 먼저 사라진다.
    ServerBootObject<HostSettings> settings(allocator);
    ServerBootObject<LogHost> host(allocator);
    // 설정 부트의 실패는 HostSettings가 기록한다.
    if (!settings->Initialize(boot)) {
        return ServerExitFailed;
    }

    const char* configPath = arguments.Value().configPath;
    const StringView metricsPath = arguments.Value().metricsPath;
    const StringView levelsPath = arguments.Value().levelsPath;
    const StringView bots = arguments.Value().bots;
    if (!settings->LoadFiles() ||
        (configPath != nullptr &&
         !settings->AddFile(config::ConfigLayer::Project, "Engine", configPath)) ||
        !settings->ApplyCommandLine(context.Arguments()) ||
        (!metricsPath.IsEmpty() &&
         !settings->AddSessionAssignment("--net-metrics-file", "net.metrics.file", metricsPath)) ||
        (!levelsPath.IsEmpty() &&
         !settings->AddSessionAssignment("--net-levels-file", "net.levels.file", levelsPath)) ||
        (!bots.IsEmpty() &&
         !settings->AddSessionAssignment("--net-bots", "net.bots.count", bots)) ||
        !settings->CompleteStartup()) {
        return ServerExitUsage;
    }

    config::ConfigContext& values = settings->Context();
    if (auto started = host->Start(LogSystemConfig::ForEngineHost(), &values, desc.name);
        !started) {
        return FailServerStage("starting the log", started.Error());
    }

    int exitCode = ServerExitFailed;
    {
        LogSystem& logs = host->System();
        const LogInstallScope installed(logs);
        // 문구는 원문으로 둔다. 서버는 플레이어의 언어를 모르고 클라이언트가 푼다.
        SourceTextContextProvider texts;
        const TextContextProviderScope textInstalled(&texts);
        (void)logs.SetThreadName("GameThread");
        (void)host->Watch(values);
        // 개발 빌드는 설정 파일을 감시해 frame의 sync 지점에서 다시 읽는다(출시 규칙이면
        // Unsupported이고 기록하지 않는다).
        (void)settings->StartHotReload();
        ProjectPluginSet plugins;
        if (ResolveServerPlugins(directories, plugins)) {
            exitCode = RunServerWithTrace(
                {context, desc, arguments.Value(), directories, values, plugins}, logs);
        }
    }

    host->Stop();
    if (host->WriterAbandoned()) {
        // 멈춘 sink에 걸린 출력 스레드가 LogHost와 설정 문맥을 아직 쓸 수 있다. 파괴하지 않고 정적
        // 소멸 없이 끝낸다(LogHost::Stop 설명).
        host.Abandon();
        settings.Abandon();
        context.RequestExitWithoutStaticTeardown();
    } else if (net::NetMetricsWriter::HasAbandoned()) {
        // 지표를 쓰다 막힌 스레드가 할당기와 파일 함수를 아직 쓴다. 로그와 설정은 쓰지 않는다.
        context.RequestExitWithoutStaticTeardown();
    }

    return exitCode;
}

} // namespace rocks

#undef ROCKS_NET_BOTS_USAGE
