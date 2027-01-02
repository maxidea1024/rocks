#include <Base/InitializerList.h>
#include <Base/Compiler.h>
#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/ScopeExit.h>
#include <Engine/Engine.h>
#include <Engine/EngineLog.h>
#include <Engine/EngineSubsystemCatalog.h>
#include <Engine/ModuleStartProgress.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ModuleLoader/HostServices.h>
#include <Progress/ProgressScope.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionaryBuilder.h>
#include <Object/ClassRef.h>
#include <TraceCapture/TraceCpuScope.h>
#include <World/DiagnosticText.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <World/WorldSettingsClassResolve.h>
#include <World/WorldLog.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/CrashReporting.h>
#include <Platform/File.h>
#include <Platform/Thread.h>

namespace rocks {

namespace {

// 초기화 단계 번호다. Teardown은 완료한 단계를 역순으로 정리한다.
constexpr uint32 StepTypes = 1;
constexpr uint32 StepTypesRegistered = 2;
constexpr uint32 StepObjects = 3;
constexpr uint32 StepSubsystems = 4;
constexpr uint32 StepClient = 5;

// World 실행 문맥 ID의 상위 값이다. 엔진 Registry 문맥(EngineConfig::context)과 겹치지 않는다.
constexpr uint64 WorldContextHigh = 0x524f434b53574f52ull;
// World 문맥 id 하위 값의 프로세스 안 순번이다(platform atomic). Engine마다 세면 한 프로세스의
// Engine 둘이 같은 World 문맥을 받는다(Docs/Design/EngineRuntime 6장 끝).
uint64 NextWorldContext = 0;

// 종료 hook 진행 정도다(Engine::shutdownProgress_).
constexpr uint32 ShutdownNotStarted = 0;
constexpr uint32 ShutdownBlocked = 1;
constexpr uint32 ShutdownWorkCompleted = 2;

// 초기화 단계다(Docs/Design/LoggingSystem.ko.md 13절). 실패 로그의 {Stage}와 단계마다 거는 "Stage"
// 로그 문맥이 이 표에서 온다. 단계를 더할 때는(예: GC 영구 창 닫기 PermanentRegion — Subsystems
// 바로 뒤, 프로젝트 World 클래스 해석 WorldClasses — 그 뒤) 열거자와 InitStageNames의 같은 자리에
// 함께 넣는다.
enum class InitStage : uint8 {
    TypeRegistry,
    ModuleRegistration,
    RegisterTypes,
    ObjectRegistry,
    GcScheduler,
    Subsystems,
    PermanentRegion,
    WorldClasses,
    HostSetup,
    ClientStart,
    PostEngineInit,
    ClientReady,
    Count
};

constexpr const char* InitStageNames[] = {
    "TypeRegistry", "ModuleRegistration", "RegisterTypes",   "ObjectRegistry",
    "GcScheduler",  "Subsystems",         "PermanentRegion", "WorldClasses",
    "HostSetup",    "ClientStart",        "PostEngineInit",  "ClientReady",
};

static_assert(sizeof(InitStageNames) / sizeof(InitStageNames[0]) ==
                  static_cast<usize>(InitStage::Count),
              "every InitStage needs a name in InitStageNames");

const char* InitStageName(InitStage stage) noexcept {
    return InitStageNames[static_cast<usize>(stage)];
}

// Engine::Initialize 진행 구간의 몫이다(Docs/Design/SplashScreen 8.1절 — 엔진 단계 모듈 60,
// Registry·EngineSubsystem 30, PostEngineInit 10). 바인딩 없는 실행에서는 구간이 아무 일도 하지
// 않는다.
constexpr double EngineInitTotalWork = 100.0;
constexpr double EngineInitModulesWork = 60.0;
constexpr double EngineInitSubsystemsWork = 30.0;
constexpr double EngineInitFinishWork = 10.0;
// 구간 문구다(Docs/Design/Localization 9.2d절 LZ2d1).
constexpr TextLiteral EngineInitModulesText =
    Loc("Engine.Progress.StartingModules", "Starting engine modules");
constexpr TextLiteral EngineInitSubsystemsText =
    Loc("Engine.Progress.CreatingSubsystems", "Creating engine subsystems");
constexpr TextLiteral EngineInitFinishText =
    Loc("Engine.Progress.Finishing", "Finishing engine startup");
static_assert(EngineInitModulesWork + EngineInitSubsystemsWork + EngineInitFinishWork ==
                  EngineInitTotalWork,
              "Engine::Initialize progress steps must fill the scope");

// 진행 단계에 들어간다. 문구는 보고가 쓰일 때만 Text로 만든다.
void EnterEngineInitStep(ProgressScope& scope, double work, const TextLiteral& message) noexcept {
    if (!scope.IsReporting()) {
        scope.EnterStep(work);
        return;
    }

    scope.EnterStep(work, message);
}

// 초기화 단계 하나 동안 "Stage" 로그 문맥을 건다.
class InitStageContext {
public:
    explicit InitStageContext(InitStage stage) noexcept
        : scope_("Stage", StringView(InitStageName(stage))) {
    }

private:
    LogContextScope scope_;
};

// 실패를 하나 모은다. 첫 오류와 그 단계 이름만 남긴다.
void KeepFirst(Result<void>& outcome, const char*& failedStage, Result<void>&& step,
               const char* stage) noexcept {
    if (!step && outcome) {
        outcome = Move(step);
        failedStage = stage;
    }
}

// 엔진 Registry는 서브시스템 초기화 동안 영구 창을 연다(Docs/Design/GarbageCollectionScale.ko.md
// 13.7절).
RegistryOptions EngineRegistryOptions(NamePool& names) noexcept {
    RegistryOptions options;
    options.permanentRegion = true;
    // 엔진 이름 pool이다(31.2절).
    options.names = &names;
    return options;
}

// 진단 콘솔 명령이다(Docs/Design/EngineRuntime 22.1절). 대상은 BindCommand로 묶은 Engine이다.
Result<void> RunDumpSubsystems(cvar::CommandContext& context) noexcept;
Result<void> RunDumpTicks(cvar::CommandContext& context, StringView world) noexcept;

constinit cvar::ConsoleCommand EngineDumpSubsystemsCommand =
    cvar::Command<&RunDumpSubsystems>("engine.dumpsubsystems")
        .Help("Print every subsystem layer: initialization order and skipped subsystems");

constinit cvar::ConsoleCommand WorldDumpTicksCommand =
    cvar::Command<&RunDumpTicks>("world.dumpticks")
        .Help("Print the tick graph of every world, or of the named world: world.dumpticks Main");

// 진단 텍스트를 콘솔 sink에 쓰고 Info 로그로 남긴다.
Result<void> Report(cvar::CommandContext& context, const LogCategory& category,
                    const String& text) noexcept {
    Log::Info(category, "{Dump}", text.View());
    return context.Write(text.View());
}

Result<void> RunDumpSubsystems(cvar::CommandContext& context) noexcept {
    Engine* engine = context.Target<Engine>();
    if (engine == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(context.GetAllocator());
    if (auto dumped = engine->DumpSubsystems(text); !dumped) {
        return dumped;
    }

    return Report(context, LogEngine, text);
}

Result<void> RunDumpTicks(cvar::CommandContext& context, StringView world) noexcept {
    Engine* engine = context.Target<Engine>();
    if (engine == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String text(context.GetAllocator());
    if (auto dumped = engine->DumpTickGraphs(text, world); !dumped) {
        return dumped;
    }

    return Report(context, LogWorldTick, text);
}

} // namespace

const char* EngineStateName(EngineState state) noexcept {
    switch (state) {
    case EngineState::Uninitialized:
        return "Uninitialized";
    case EngineState::Initializing:
        return "Initializing";
    case EngineState::Running:
        return "Running";
    case EngineState::Stopping:
        return "Stopping";
    case EngineState::Stopped:
        return "Stopped";
    case EngineState::Failed:
        return "Failed";
    }

    return "Unknown";
}

namespace {

// 크래시 기록 단계를 알린다. 프로세스에 하나인 상태라 EngineConfig::publishProcessState가 거짓인
// Engine은 알리지 않는다.
void SetEngineRunPhase(const EngineConfig& config, platform::RunPhase phase,
                       const char* stage) noexcept {
    if (config.publishProcessState) {
        platform::SetRunPhase(phase, stage);
    }
}

// 초기화 동안 드라이버·외부 라이브러리가 처리되지 않은 예외 filter를 바꿨는지 본다(설계 8.6절).
// 바꿨으면 그 filter를 두고(교환 확인이 되돌린다) 외부 스레드 크래시가 보고되지 않는다고 알린다.
void WarnIfCrashFilterReplaced() noexcept {
    if (!platform::CheckUnhandledCrashFilter()) {
        Log::Warning(LogEngine,
                     "Another component replaced the unhandled exception filter; crashes "
                     "on threads outside Rocks may not be reported");
    }
}

} // namespace

void Engine::DispatchAppLifecycleEvent(platform::AppLifecycleEvent event) noexcept {
    if (state_ != EngineState::Running) {
        return;
    }

    Log::Info(LogEngine, "App lifecycle: {Event}", platform::AppLifecycleEventName(event));
    ObjectAccessScope scope(objects_->OwnerAccess());
    for (usize index = 0; index < subsystems_.Count(); ++index) {
        subsystems_.At(index)->OnAppLifecycleEvent(*this, event);
    }

    if (config_.client != nullptr) {
        config_.client->OnAppLifecycleEvent(*this, event);
    }
}

void Engine::RequestExit() noexcept {
    if constexpr (!IsReleaseBuild) {
        // 소유 스레드 규약(설계 20절). Initialize 전에는 소유자가 없다.
        ROCKS_ASSERT(ownerThread_ == 0 || ownerThread_ == platform::CurrentThreadId());
    }

    exitRequested_ = true;
}

Engine::Engine(Allocator& allocator) noexcept
    : allocator_(allocator), subsystems_(allocator), outerObjects_(allocator), worlds_(allocator) {
}

Engine::~Engine() {
    auto finished = Shutdown();
    (void)finished;
    // 종료 hook의 실패는 보고만 하고 정리를 마친다. 끝내지 못한 경우(World·객체를 밖에서 붙잡음)만
    // 수명 오류다.
    if (state_ != EngineState::Stopped && state_ != EngineState::Failed &&
        state_ != EngineState::Uninitialized) {
        Log::Fatal(
            LogEngine,
            "Engine destroyed in state {State} while worlds or objects are still held outside",
            EngineStateName(state_));
    }
}

ObjectRegistry& Engine::Objects() noexcept {
    if (!objects_) {
        Log::Fatal(LogEngine, "Engine::Objects called before initialization");
    }

    return *objects_;
}

NamePool& Engine::Names() noexcept {
    if (activeNames_ == nullptr) {
        Log::Fatal(LogEngine, "Engine::Names called before initialization");
    }

    return *activeNames_;
}

const tags::TagDictionary& Engine::Tags() const noexcept {
    if (activeTags_ == nullptr) {
        Log::Fatal(LogEngine, "Engine::Tags called before initialization");
    }

    return *activeTags_;
}

namespace {

// 엔진 태그 사전을 소스 폴더와 C++ 선언으로 빌드한다(Docs/Design/TagDictionary.ko.md 7절). 소스
// 오류는 목록을 로그에 남기고 InvalidArgument다.
Result<void> BuildEngineTagDictionary(Allocator& allocator, const EngineConfig& config,
                                      tags::TagDictionary& out) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    if (auto added = builder.TryAddRegisteredNatives(); !added) {
        return added;
    }

    platform::FileSystem& files =
        config.tagFiles != nullptr ? *config.tagFiles : platform::PhysicalFileSystem();
    uint32 fileCount = 0;
    for (const StringView directory : config.tagDirectories) {
        uint32 added = 0;
        if (auto read = builder.TryAddDirectory(files, directory, &added); !read) {
            return read;
        }

        fileCount += added;
    }

    StringBuilder<1024> report(allocator);
    if (auto built = builder.TryBuild(out, report); !built) {
        if (built.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogEngine, "The tag dictionary sources have errors:\n{Report}",
                       report.View());
        }

        return built;
    }

    Log::Info(LogEngine, "Tag dictionary: {Tags} tags from {Files} files", out.Count(), fileCount);
    return Result<void>::Success();
}

} // namespace

Result<void> Engine::Initialize(const EngineConfig& config) noexcept {
    // 호출 순서 오류는 호출자가 다룬다(로그를 남기지 않는다).
    if (state_ != EngineState::Uninitialized) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 started = platform::MonotonicNanoseconds();
    state_ = EngineState::Initializing;
    config_ = config;
    ownerThread_ = platform::CurrentThreadId();
    // 크래시 기록의 단계 이름이다(설계 LC6). 프레임마다가 아니라 단계가 바뀔 때만 쓴다.
    SetEngineRunPhase(config_, platform::RunPhase::Startup, EngineStageInitialize);
    // 실패를 확정하는 곳이 여기라 한 번만 기록한다(호스트는 다시 기록하지 않는다).
    auto fail = [this](InitStage stage, ErrorCode error) noexcept {
        Log::Error(LogEngine, "Engine initialization failed at {Stage}: {Error}",
                   InitStageName(stage), ErrorCodeName(error));
        // 초기화 실패의 되돌리기는 정리 단계이고, 끝나면 정리 끝이다(설계 LC6 리뷰).
        SetEngineRunPhase(config_, platform::RunPhase::Shutdown, EngineStageShutdown);
        Teardown(initializedSteps_, InitStageName(stage));
        SetEngineRunPhase(config_, platform::RunPhase::Shutdown, EngineStageStopped);
        state_ = EngineState::Failed;
        return Result<void>::Failure(error);
    };

    // 바깥 이름 pool 계약이다(31.2절 바깥 pool — 단계를 시작하기 전에 값싸게 거부한다). 한도는 pool
    // 소유자가 정했고, 닫힌 pool은 나중 intern 실패로 엉뚱한 단계에서 드러난다.
    if (config_.sharedNames != nullptr) {
        if (!(config_.names == NamePoolConfig{})) {
            Log::Error(LogEngine, "EngineConfig::names cannot set limits when "
                                  "EngineConfig::sharedNames borrows a name pool");
            return fail(InitStage::ObjectRegistry, ErrorCode::InvalidArgument);
        }

        if (!config_.sharedNames->Stats().accepting) {
            Log::Error(LogEngine, "EngineConfig::sharedNames is not an open name pool");
            return fail(InitStage::ObjectRegistry, ErrorCode::InvalidArgument);
        }
    }

    // 바깥 태그 사전 계약이다(Docs/Design/TagDictionary.ko.md 7절 바깥 사전 — 이름 pool과 같이 단계
    // 전에 거부한다). 소스가 둘이면 어느 쪽인지 조용히 고르지 않고, 결합하지 않은 사전은 C++ 태그
    // 번호가 비어 태그 비교가 틀린다(Engine이 대신 결합하면 누가 풀지가 흐려진다).
    if (config_.sharedTags != nullptr) {
        if (!config_.tagDirectories.IsEmpty() || config_.tagFiles != nullptr) {
            Log::Error(LogEngine, "EngineConfig::tagDirectories and tagFiles cannot be given "
                                  "when EngineConfig::sharedTags borrows a tag dictionary");
            return fail(InitStage::ObjectRegistry, ErrorCode::InvalidArgument);
        }

        if (!tags::IsNativeTagsBound(*config_.sharedTags)) {
            Log::Error(LogEngine, "EngineConfig::sharedTags is not bound to the C++ tags "
                                  "(tags::BindNativeTags)");
            return fail(InitStage::ObjectRegistry, ErrorCode::InvalidArgument);
        }
    }

    // 시작 화면 진행(Docs/Design/SplashScreen 8.1절): 엔진 단계 모듈 → Registry·Subsystem → 마무리.
    ProgressScope progress(EngineInitTotalWork);
    EnterEngineInitStep(progress, EngineInitModulesWork, EngineInitModulesText);
    {
        InitStageContext stage(InitStage::TypeRegistry);
        auto types = UniquePtr<TypeRegistry>::TryMake(allocator_, allocator_);
        if (!types) {
            return fail(InitStage::TypeRegistry, types.Error());
        }

        types_ = Move(types.Value());
        initializedSteps_ = StepTypes;
    }

    {
        InitStageContext stage(InitStage::ModuleRegistration);
        auto modules = UniquePtr<ModuleRegistration>::TryMake(allocator_, *types_, allocator_);
        if (!modules) {
            return fail(InitStage::ModuleRegistration, modules.Error());
        }

        modules_ = Move(modules.Value());
    }

    {
        // 모듈 타입(로더의 타입 등록기 — World 등) -> 게임 리플렉션 모듈(엔진 ModuleRegistration)
        // -> native 타입 순서다. native 파생은 리플렉션 base가 등록된 뒤에만 등록된다.
        InitStageContext stage(InitStage::RegisterTypes);
        auto registered = AttachModuleTypes();
        if (registered && config_.registerModuleTypes != nullptr) {
            registered = config_.registerModuleTypes(*modules_);
        }

        if (registered && config_.registerTypes != nullptr) {
            registered = config_.registerTypes(*types_);
        }

        if (!registered) {
            return fail(InitStage::RegisterTypes, registered.Error());
        }

        initializedSteps_ = StepTypesRegistered;
    }

    EnterEngineInitStep(progress, EngineInitSubsystemsWork, EngineInitSubsystemsText);
    {
        InitStageContext stage(InitStage::ObjectRegistry);
        // 엔진 태그 사전을 Registry보다 먼저 빌드한다(Docs/Design/TagDictionary.ko.md 7절 — World·
        // 스크립트가 빌린다). 바깥 사전이면 빌드·결합하지 않는다(계약은 맨 앞에서 보았다).
        if (config_.sharedTags != nullptr) {
            activeTags_ = config_.sharedTags;
        } else {
            auto dictionary = UniquePtr<tags::TagDictionary>::TryMake(allocator_, allocator_);
            if (!dictionary) {
                return fail(InitStage::ObjectRegistry, dictionary.Error());
            }

            if (auto built = BuildEngineTagDictionary(allocator_, config_, *dictionary.Value());
                !built) {
                return fail(InitStage::ObjectRegistry, built.Error());
            }

            tags_ = Move(dictionary.Value());
            activeTags_ = tags_.Get();
            // 같은 프로세스의 다른 Engine 사전과 C++ 태그 번호가 다르거나 결합 목록이 차면
            // 실패다(원인은 Tags가 기록했다 — 번호가 다른 사전으로 돌면 태그 비교가 틀린다).
            if (!tags::BindNativeTags(*tags_).bound) {
                return fail(InitStage::ObjectRegistry, ErrorCode::InvalidArgument);
            }
        }

        // 엔진 이름 pool을 Registry보다 먼저 연다(31.2절 — Registry·World가 빌린다).
        // 바깥 pool이면 만들지 않는다(31.2절 바깥 pool — 계약은 맨 앞에서 보았다).
        if (config_.sharedNames != nullptr) {
            activeNames_ = config_.sharedNames;
        } else {
            auto names = UniquePtr<NamePool>::TryMake(allocator_, allocator_);
            if (!names) {
                return fail(InitStage::ObjectRegistry, names.Error());
            }

            if (auto opened = names.Value()->Initialize(config_.names); !opened) {
                return fail(InitStage::ObjectRegistry, opened.Error());
            }

            names_ = Move(names.Value());
            activeNames_ = names_.Get();
        }

        // 서브시스템 초기화 동안 만든 객체는 영구 영역에 둔다(GC 표식·sweep 비용 없음 — GC 설계
        // 13.7절, Docs/Design/GarbageCollectionScale.ko.md). 초기화 뒤 닫는다.
        auto objects = UniquePtr<ObjectRegistry>::TryMake(
            allocator_, allocator_, *types_, config_.context, EngineRegistryOptions(*activeNames_));
        if (!objects) {
            return fail(InitStage::ObjectRegistry, objects.Error());
        }

        objects_ = Move(objects.Value());
        initializedSteps_ = StepObjects;
    }

    {
        // World GC 표식 scheduler다(GC 설계 17.4절). World를 만들기 전에 시작하고 World를 모두
        // 파괴한 뒤 끝낸다.
        InitStageContext stage(InitStage::GcScheduler);
        uint32 workers = config_.gcWorkers;
        if (workers != EngineConfig::GcWorkersAuto && workers > EngineConfig::MaxGcWorkers) {
            return fail(InitStage::GcScheduler, ErrorCode::InvalidArgument);
        }

        if (workers == EngineConfig::GcWorkersAuto) {
            const uint32 processors = platform::LogicalProcessorCount();
            workers = processors > 1 ? processors - 1 : 0;
            workers =
                workers < EngineConfig::MaxAutoGcWorkers ? workers : EngineConfig::MaxAutoGcWorkers;
        }

        if (workers != 0) {
            auto scheduler = UniquePtr<WorkerScheduler>::TryMake(allocator_, allocator_);
            if (!scheduler) {
                return fail(InitStage::GcScheduler, scheduler.Error());
            }

            WorkerSchedulerConfig schedulerConfig;
            schedulerConfig.workerCount = workers;
            // 프레임마다 ParallelFor를 여러 번 부른다(GC 표식, 네트워크 송신). helper와 worker가
            // 아직 놓지 않은 기록이 두 배, 함께 도는 다른 작업의 몫이 두 배다.
            schedulerConfig.keptRecords = workers * 4;
            if (auto started = scheduler.Value()->Start(schedulerConfig); !started) {
                return fail(InitStage::GcScheduler, started.Error());
            }

            gcScheduler_ = Move(scheduler.Value());
        }
    }

    {
        InitStageContext stage(InitStage::Subsystems);
        Array<EngineSubsystemType> types(allocator_);
        Result<void> subsystems = CollectSubsystemTypes(types);
        if (subsystems) {
            ObjectAccessScope scope(objects_->OwnerAccess());
            subsystems = subsystems_.Initialize(types.View(), *this);
        }

        if (!subsystems) {
            return fail(InitStage::Subsystems, subsystems.Error());
        }

        for (const SkippedSubsystem& skipped : subsystems_.Skipped()) {
            if (skipped.reason == SubsystemSkipReason::MissingDependency) {
                Log::Warning(
                    LogEngine,
                    "Skipped engine subsystem {Subsystem}: dependency {Dependency} was not "
                    "created ({Code})",
                    skipped.name, skipped.missing, DiagSubsystemSkippedMissingDependency);
            }
        }

        initializedSteps_ = StepSubsystems;
        // 계약 키(16.7절)는 모든 Subsystem이 초기화된 뒤 모은다. 실패하면 Teardown이 Subsystem을
        // 정리한다.
        if (auto collected = CollectOuterObjectKeys(); !collected) {
            return fail(InitStage::Subsystems, collected.Error());
        }
    }

    {
        // 영구 창은 서브시스템 초기화까지만 연다(13.7절). 닫지 못하면 초기화가 실패한다.
        InitStageContext stage(InitStage::PermanentRegion);
        if (auto closed = objects_->ClosePermanentRegion(objects_->OwnerAccess()); !closed) {
            return fail(InitStage::PermanentRegion, closed.Error());
        }
    }

    {
        // 프로젝트 WorldSettings 클래스를 한 번 정한다(Docs/Design/WorldSettings 2.6절 — client가
        // 기본 맵을 열기 전). 실패하면 Error 한 줄 뒤 초기화 실패다(기본 클래스로 대신하지 않는다).
        InitStageContext stage(InitStage::WorldClasses);
        auto resolved = ResolveWorldSettingsClass();
        if (!resolved) {
            return fail(InitStage::WorldClasses, resolved.Error());
        }

        worldSettingsType_ = resolved.Value();
    }

    if (config_.hooks != nullptr) {
        // 호스트가 만든 재료를 Subsystem에 붙인다(16.9절 ERD251 — client가 World를 열기 전).
        InitStageContext stage(InitStage::HostSetup);
        Result<void> prepared = Result<void>::Success();
        {
            ObjectAccessScope scope(objects_->OwnerAccess());
            prepared = config_.hooks->OnSubsystemsReady(*this);
        }

        if (!prepared) {
            return fail(InitStage::HostSetup, prepared.Error());
        }
    }

    {
        InitStageContext stage(InitStage::ClientStart);
        if (config_.client != nullptr) {
            Result<void> clientStarted = Result<void>::Success();
            {
                ObjectAccessScope scope(objects_->OwnerAccess());
                clientStarted = config_.client->OnEngineStart(*this);
            }

            if (!clientStarted) {
                return fail(InitStage::ClientStart, clientStarted.Error());
            }
        }

        initializedSteps_ = StepClient;
    }

    {
        // 클라이언트 시작 뒤 첫 프레임 전 단계다(UE PostEngineInit). 실패하면 시작한 클라이언트를
        // 먼저 멈춘 뒤 초기화 실패 정리를 한다.
        EnterEngineInitStep(progress, EngineInitFinishWork, EngineInitFinishText);
        InitStageContext stage(InitStage::PostEngineInit);
        if (auto started = StartPostEngineInitModules(); !started) {
            if (config_.client != nullptr) {
                ObjectAccessScope scope(objects_->OwnerAccess());
                config_.client->OnEngineShutdown(*this);
            }

            return fail(InitStage::PostEngineInit, started.Error());
        }
    }

    state_ = EngineState::Running;
    BindConsoleCommands();
    SetEngineRunPhase(config_, platform::RunPhase::Running, EngineStageReady);
    WarnIfCrashFilterReplaced();
    lastClock_ = platform::MonotonicNanoseconds();
    Log::Info(LogEngine, "Engine initialized with {SubsystemCount} subsystems in {Ms:.2f} ms",
              static_cast<uint32>(subsystems_.Count()),
              static_cast<double>(lastClock_ - started) * 1.0e-6);

    // Running에서 client가 시작 일(기본 맵 열기 등 — CreateWorld가 필요한 일)을 한다(UE
    // UGameEngine::Start, Docs/Design/EngineRuntime 18.2절). 실패하면 이미 연 World까지 정상 종료
    // 순서로 정리하고 Failed로 끝낸다.
    if (config_.client != nullptr) {
        Result<void> ready = Result<void>::Success();
        {
            InitStageContext stage(InitStage::ClientReady);
            ObjectAccessScope scope(objects_->OwnerAccess());
            ready = config_.client->OnEngineReady(*this);
        }

        if (!ready) {
            Log::Error(LogEngine, "Engine initialization failed at {Stage}: {Error}",
                       InitStageName(InitStage::ClientReady), ErrorCodeName(ready.Error()));
            auto stopped = Shutdown();
            if (!stopped && state_ == EngineState::Stopping) {
                // 외부 보유권으로 끝내지 못했다. Stopping에 남겨 소멸자·호출자가 다시 정리한다.
                return Result<void>::Failure(ready.Error());
            }

            state_ = EngineState::Failed;
            return Result<void>::Failure(ready.Error());
        }
    }

    return Result<void>::Success();
}

void Engine::Teardown(uint32 completedSteps, const char* stage) noexcept {
    // 초기화 실패 경로다. World·client는 아직 없거나 시작하지 않았다. 남은 단계를 역순으로
    // 정리한다. Subsystem 초기화 도중 실패했어도 앞서 성공한 Subsystem은 Initialize가 이미
    // 정리했다.
    if (completedSteps >= StepSubsystems && objects_) {
        ObjectAccessScope scope(objects_->OwnerAccess());
        outerObjects_.Clear();
        subsystems_.Deinitialize(*this);
    }

    // World는 아직 없다(초기화 실패 경로). scheduler를 끝내지 못하는 것은 worker가 남은 작업을
    // 돌려주지 않는 불변식 위반이다.
    if (auto stopped = StopGcScheduler(); !stopped) {
        Log::Fatal(LogEngine,
                   "Engine GC scheduler could not shut down after initialization failure at "
                   "{Stage}: {Error}",
                   stage, ErrorCodeName(stopped.Error()));
    }

    if (completedSteps >= StepObjects && objects_) {
        auto collected = objects_->Collect(objects_->OwnerAccess());
        (void)collected;
        auto closed = objects_->Shutdown(objects_->OwnerAccess());
        if (!closed) {
            Log::Fatal(LogEngine,
                       "Engine {Registry} could not shut down after initialization failure at "
                       "{Stage}: {Error}",
                       "ObjectRegistry", stage, ErrorCodeName(closed.Error()));
        }

        objects_.Reset();
    }

    // 타입은 Unregister하지 않는다(Shutdown 설명). 붙잡은 lease를 놓고 모듈 타입 등록기를 뗀 뒤
    // TypeRegistry가 등록 기록(등록 함수가 버린 native 토큰 포함)을 dependent 순서로 반납한다.
    modules_.Reset();
    DetachModuleTypes();
    if (completedSteps >= StepTypes && types_) {
        auto closed = types_->Shutdown();
        if (!closed) {
            Log::Fatal(LogEngine,
                       "Engine {Registry} could not shut down after initialization failure at "
                       "{Stage}: {Error}",
                       "TypeRegistry", stage, ErrorCodeName(closed.Error()));
        }

        types_.Reset();
    }

    // 엔진 이름 pool은 마지막에 닫는다(Registry가 모두 닫혔다 — 남은 lease는 수명 위반).
    if (names_) {
        if (auto closed = names_->Shutdown(); !closed) {
            Log::Fatal(LogEngine,
                       "Engine {Registry} could not shut down after initialization failure at "
                       "{Stage}: {Error}",
                       "NamePool", stage, ErrorCodeName(closed.Error()));
        }

        names_.Reset();
    }

    activeNames_ = nullptr;

    // 바깥 사전은 결합을 풀지 않는다(소유자 몫 — TagDictionary 7절).
    activeTags_ = nullptr;
    if (tags_) {
        tags::UnbindNativeTags(*tags_);
        tags_.Reset();
    }

    initializedSteps_ = 0;
}

Result<void> Engine::CollectSubsystemTypes(Array<EngineSubsystemType>& out) const noexcept {
    const Span<const EngineSubsystemType> listed = config_.subsystems;
    if (auto appended = out.TryAppend(listed); !appended || !config_.moduleSubsystems) {
        return appended;
    }

    const auto* catalog = config_.modules->Services().Find<EngineSubsystemCatalog>();
    if (catalog == nullptr) {
        Log::Error(LogEngine, "EngineConfig::moduleSubsystems is set but the engine module loader "
                              "offers no engine subsystem catalog");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto collected = catalog->Collect(out); !collected) {
        return collected;
    }

    const auto find = [&out](SubsystemKey key, usize end) noexcept {
        usize at = 0;
        while (at < end && out[at].key != key) {
            ++at;
        }

        return at;
    };
    for (usize at = listed.Size(); at < out.Size(); ++at) {
        if (find(out[at].key, listed.Size()) != listed.Size()) {
            Log::Error(LogEngine,
                       "The engine subsystem {Subsystem} is listed in EngineConfig and also "
                       "offered by module {Owner}",
                       out[at].name, catalog->OwnerOf(out[at].key));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 뺀 항목에 의존하는 항목도 빠져야 하므로 더 빠질 것이 없을 때까지 본다.
    for (usize at = listed.Size(); at < out.Size();) {
        bool complete = true;
        for (const SubsystemKey dependency : out[at].dependencies) {
            complete = complete && find(dependency, out.Size()) != out.Size();
        }

        if (complete) {
            ++at;
            continue;
        }

        Log::Info(LogEngine,
                  "The engine subsystem {Subsystem} of module {Owner} is not used: this host does "
                  "not have a subsystem it requires",
                  out[at].name, catalog->OwnerOf(out[at].key));
        static_cast<void>(out.TryRemoveAt(at)); // 줄이기는 실패하지 않는다
        at = listed.Size();
    }

    return Result<void>::Success();
}

void Engine::BindConsoleCommands() noexcept {
    if (config_.settings == nullptr || consoleBound_) {
        return;
    }

    // 영역은 같은 문맥의 다른 Engine이 이미 더했을 수 있다(AlreadyExists는 성공으로 본다).
    for (StringView region : {StringView("engine"), StringView("world")}) {
        auto added = config_.settings->RegisterConsoleRegion(region);
        if (!added && added.Error() != ErrorCode::AlreadyExists) {
            Log::Warning(LogEngine, "Engine console region {Region} could not be added: {Error}",
                         region, ErrorCodeName(added.Error()));
            return;
        }
    }

    auto registered =
        config_.settings->Register(EngineDumpSubsystemsCommand, WorldDumpTicksCommand);
    if (registered) {
        registered = config_.settings->BindCommand(EngineDumpSubsystemsCommand, *this);
    }

    if (registered) {
        registered = config_.settings->BindCommand(WorldDumpTicksCommand, *this);
    }

    if (!registered) {
        Log::Warning(LogEngine, "Engine diagnostic console commands are unavailable: {Error}",
                     ErrorCodeName(registered.Error()));
        // 앞 명령만 묶였을 수 있다(다른 스레드 등 등록 자체가 거절된 경우는 묶인 것이 없다 — 풀기도
        // 같은 이유로 거절되므로 묶었을 때만 푼다).
        consoleBound_ = true;
        UnbindConsoleCommands();
        return;
    }

    consoleBound_ = true;
}

void Engine::UnbindConsoleCommands() noexcept {
    // 묶지 않았으면 부르지 않는다(설정 문맥 소유 스레드가 다르면 풀기가 Fatal이다).
    if (config_.settings == nullptr || !consoleBound_) {
        return;
    }

    // 다른 Engine이 묶은 대상은 그대로 둔다(UnbindCommand는 대상이 같을 때만 푼다).
    auto first = config_.settings->UnbindCommand(EngineDumpSubsystemsCommand, *this);
    auto second = config_.settings->UnbindCommand(WorldDumpTicksCommand, *this);
    (void)first;
    (void)second;
    consoleBound_ = false;
}

Result<void> Engine::DumpSubsystems(String& out) noexcept {
    Result<void> written = subsystems_.Describe(out, "Engine");
    if (written && config_.client != nullptr) {
        ObjectAccessScope scope(objects_->OwnerAccess());
        written = config_.client->DescribeSubsystems(*this, out);
    }

    for (usize index = 0; written && index < worlds_.Size(); ++index) {
        written = worlds_[index].world->DumpSubsystems(out);
    }

    return written;
}

Result<void> Engine::DumpTickGraphs(String& out, StringView world) noexcept {
    bool found = world.IsEmpty();
    Result<void> written = Result<void>::Success();
    for (usize index = 0; written && index < worlds_.Size(); ++index) {
        World& candidate = *worlds_[index].world;
        if (!world.IsEmpty() && candidate.Name() != world) {
            continue;
        }

        found = true;
        written = candidate.DumpTickGraph(out);
    }

    if (!written) {
        return written;
    }

    return found ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

void* Engine::FindOuterObject(SubsystemKey key) const noexcept {
    // Subsystem 키는 EngineSubsystem*를 void*로 넘긴다(GetEngineSubsystem이 되돌린다).
    if (EngineSubsystem* subsystem = FindSubsystem(key)) {
        return subsystem;
    }

    for (const OuterObjectOwner& entry : outerObjects_) {
        if (entry.key == key) {
            return entry.owner->FindOuterObject(key);
        }
    }

    return nullptr;
}

Result<TypeId> Engine::ResolveWorldSettingsClass() noexcept {
    const TypeId fallback = ObjectTypeIdOf<WorldSettings>();
    if (config_.settings == nullptr) {
        return Result<TypeId>::Success(fallback);
    }

    // 절이 없으면 World 모듈 설정을 등록하지 않은 호스트다(값을 둘 자리가 없어 대신할 값도 없다).
    const auto* classes = static_cast<const WorldClassesSettings*>(
        config_.settings->FindSettings(GeneratedType<WorldClassesSettings>::Id()));
    if (classes == nullptr || classes->worldSettingsClass.IsEmpty()) {
        return Result<TypeId>::Success(fallback);
    }

    // 해석은 World 공용 함수다(Strata 셸도 같이 쓴다 — RocksStrata 41.3절 4).
    const StringView name = classes->worldSettingsClass.View();
    WorldSettingsClassFailure why{};
    auto resolved = rocks::ResolveWorldSettingsClass(*types_, name, &why);
    // 로그 문구는 공용 함수로 옮기기 전 그대로다(41.2절 D4).
    if (!resolved && why.abstract) {
        Log::Error(LogEngine,
                   "The WorldSettings class '{Name}' is abstract; set a concrete class derived "
                   "from WorldSettings",
                   name);
    } else if (!resolved && why.uninspectable) {
        Log::Error(LogEngine, "The WorldSettings class '{Name}' could not be inspected: {Error}",
                   name, ErrorCodeName(resolved.Error()));
    } else if (!resolved) {
        Log::Error(
            LogEngine, "The WorldSettings class '{Name}' could not be resolved: {Reason} ({Error})",
            name, ClassReferenceTextFailureReason(why.parse), ErrorCodeName(resolved.Error()));
    }

    return resolved;
}

Result<void> Engine::CollectOuterObjectKeys() noexcept {
    outerObjects_.Clear();
    auto refuse = [this](ErrorCode error) noexcept {
        outerObjects_.Clear();
        return Result<void>::Failure(error);
    };

    for (usize index = 0; index < subsystems_.Count(); ++index) {
        EngineSubsystem* owner = subsystems_.At(index);
        const char* name = subsystems_.NameAt(index);
        for (SubsystemKey key : owner->OuterObjectKeys()) {
            if (key == nullptr) {
                Log::Error(LogEngine, "Engine subsystem {Owner} offers a null outer object key",
                           name);
                return refuse(ErrorCode::InvalidArgument);
            }

            if (const EngineSubsystem* same = subsystems_.Find(key)) {
                const char* sameName = "";
                for (usize other = 0; other < subsystems_.Count(); ++other) {
                    if (subsystems_.At(other) == same) {
                        sameName = subsystems_.NameAt(other);
                    }
                }

                Log::Error(LogEngine,
                           "Engine subsystem {Owner} offers an outer object key that is the key "
                           "of engine subsystem {Subsystem}",
                           name, sameName);
                return refuse(ErrorCode::AlreadyExists);
            }

            for (const OuterObjectOwner& existing : outerObjects_) {
                if (existing.key == key) {
                    Log::Error(LogEngine,
                               "Engine subsystem {Second} offers an outer object key that engine "
                               "subsystem {First} already offers; an outer object key has one "
                               "owner",
                               name, existing.name);
                    return refuse(ErrorCode::AlreadyExists);
                }
            }

            if (!outerObjects_.TryPushBack(OuterObjectOwner{key, owner, name})) {
                return refuse(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

OuterSubsystemLookup Engine::SubsystemLookup() const noexcept {
    OuterSubsystemLookup lookup;
    lookup.context = this;
    lookup.find = [](const void* context, SubsystemKey key) noexcept -> void* {
        // EngineSubsystem과 그 계약 키다(16.7절 — e3-D2: GameInstance 없는 World도 계약 키를 본다).
        return static_cast<const Engine*>(context)->FindOuterObject(key);
    };
    return lookup;
}

void Engine::NotifyWorldDestroyed(World& world) noexcept {
    const bool deferring = deferWorldDestroy_;
    deferWorldDestroy_ = true;
    ObjectAccessScope scope(objects_->OwnerAccess());
    if (config_.client != nullptr) {
        config_.client->OnWorldDestroyed(*this, world);
    }

    if (initializedSteps_ >= StepSubsystems) {
        for (usize index = 0; index < subsystems_.Count(); ++index) {
            subsystems_.At(index)->OnWorldDestroyed(*this, world);
        }
    }

    deferWorldDestroy_ = deferring;
}

Result<World*> Engine::CreateWorld(const WorldCreateDesc& desc) noexcept {
    if (state_ != EngineState::Running) {
        return Result<World*>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = worlds_.TryEnsureCapacity(worlds_.Size() + 1);
    if (!reserved) {
        return Result<World*>::Failure(reserved.Error());
    }

    WorldDesc worldDesc;
    worldDesc.name = desc.name;
    worldDesc.seed = desc.seed ? desc.seed : config_.worldSeed;
    worldDesc.context = {
        WorldContextHigh,
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&NextWorldContext, uint64{1}) + 1};
    worldDesc.timeStep = desc.timeStep;
    worldDesc.objects = desc.objects;
    // 호출자가 pool을 주지 않으면 엔진 이름 pool이다(31.2절).
    if (worldDesc.objects.names == nullptr) {
        worldDesc.objects.names = activeNames_;
    }
    worldDesc.gcBudget = desc.gcBudget;
    worldDesc.gcSchedule = desc.gcSchedule;
    worldDesc.gcScheduler = desc.gcScheduler != nullptr ? desc.gcScheduler : gcScheduler_.Get();
    worldDesc.subsystems = desc.subsystems;
    // 호출자가 사전을 주지 않으면 엔진 사전이다(Docs/Design/TagDictionary.ko.md 7절).
    worldDesc.tags = desc.tags != nullptr ? desc.tags : activeTags_;
    // 호출자가 클래스를 주지 않으면 프로젝트 WorldSettings 클래스다(Docs/Design/WorldSettings
    // 2.6절).
    worldDesc.worldSettingsType =
        desc.worldSettingsType != TypeId{} ? desc.worldSettingsType : worldSettingsType_;
    worldDesc.kind = desc.kind;
    worldDesc.hasAuthority = desc.hasAuthority;
    worldDesc.streamingMode = desc.streamingMode;
    worldDesc.isDedicatedServer = desc.isDedicatedServer;
    worldDesc.outerSubsystems =
        desc.outerSubsystems.find != nullptr ? desc.outerSubsystems : SubsystemLookup();
    // World가 엔진 설정 문맥에 자기 CVar 범위를 만든다(CVarSystem 14.2절).
    worldDesc.settings = config_.settings;
    auto created = UniquePtr<World>::TryMake(allocator_, allocator_, *types_, worldDesc);
    if (!created) {
        return Result<World*>::Failure(created.Error());
    }

    UniquePtr<World> world = Move(created.Value());
    Result<void> initialized = Result<void>::Success();
    {
        LogContextScope scope("World", world->Name());
        const char* stage = "Initialize";
        initialized = world->Initialize();
        if (initialized && config_.hooks != nullptr) {
            config_.hooks->OnWorldCreated(*this, *world);
        }

        if (initialized && desc.beginPlay) {
            stage = "BeginPlay";
            initialized = world->BeginPlay();
        }

        if (!initialized) {
            // 상태 오류(입력 검사)는 위에서 호출자에게 돌려줬다. 여기 실패는 World 내부 단계다.
            Log::Error(LogEngine, "World {World} failed during {Stage}: {Error}", world->Name(),
                       stage, ErrorCodeName(initialized.Error()));
        }
    }

    if (!initialized) {
        // 정리는 끝까지 해야 한다: 이 World는 아직 Engine 표에 없어 미룬 파괴로 다시 시도할 길이
        // 없고, 버리면 바깥 계층(예: World 서비스가 묶은 session)이 해제된 World를 가리킨 채
        // 남는다(16.7절).
        auto finished = world->Shutdown();
        if (!finished) {
            Log::Fatal(LogEngine,
                       "World {World} could not shut down after its creation failed ({Error}); "
                       "the engine cannot keep or retry it",
                       world->Name(), ErrorCodeName(finished.Error()));
        }

        // Log::Fatal은 돌아오지 않는다 — 여기 오면 Shutdown이 끝났다.
        NotifyWorldDestroyed(*world);
        return Result<World*>::Failure(initialized.Error());
    }

    World* pointer = world.Get();
    auto added = worlds_.TryEmplaceBack();
    // 용량을 위에서 확보했다.
    added.Value()->world = Move(world);
    return Result<World*>::Success(pointer);
}

void Engine::AnnounceWorldEnding(World& world) noexcept {
    for (WorldContext& context : worlds_) {
        if (context.world.Get() != &world) {
            continue;
        }

        if (!context.endingNoted) {
            context.endingNoted = true;
            if (config_.hooks != nullptr) {
                // 이 안의 DestroyWorld는 미룬다. World는 아직 끝내지 않았다.
                const bool deferring = deferWorldDestroy_;
                deferWorldDestroy_ = true;
                config_.hooks->OnWorldEnding(*this, world);
                deferWorldDestroy_ = deferring;
            }
        }

        return;
    }
}

bool Engine::IsWorldEnding(const World& world) const noexcept {
    for (const WorldContext& context : worlds_) {
        if (context.world.Get() == &world) {
            return context.endingNoted || context.pendingDestroy;
        }
    }

    return false;
}

Result<void> Engine::DestroyWorldNow(usize index) noexcept {
    // 정리 hook이 부른 DestroyWorld는 5단계로 미룬다(이 World를 배열에서 빼는 중이다).
    const bool deferring = deferWorldDestroy_;
    deferWorldDestroy_ = true;
    World* target = worlds_[index].world.Get();
    const EndPlayReason reason = worlds_[index].endReason;
    AnnounceWorldEnding(*target);
    // 게임 진행 중이면 정리 이유로 먼저 끝낸다(Shutdown은 그다음 — 17.6절).
    auto ended = target->EndPlay(reason);
    (void)ended;
    auto finished = target->Shutdown(reason);
    // 저장소를 놓기 직전에 client와 Engine Subsystem에 알린다(UE OnPreWorldFinishDestroy 자리 —
    // World 포인터를 든 GameInstance·ScriptGame이 비운다, Docs/Design/EngineRuntime 18.6절·16.7절).
    // 이 안의 DestroyWorld도 미룬다.
    if (finished) {
        NotifyWorldDestroyed(*target);
    }

    deferWorldDestroy_ = deferring;
    // 정리 hook이 다른 World를 미룬 파괴에 넣었어도 배열 자리는 그대로다(만들기만 하면 뒤에
    // 붙는다).
    WorldContext& context = worlds_[index];
    if (!finished) {
        // 외부가 Borrow·RootRef를 보유하고 있다. 지연 작업에서 다시 시도한다.
        context.pendingDestroy = true;
        context.destroyError = finished.Error();
        if (!context.destroyDeferred) {
            context.destroyDeferred = true;
            context.destroyDeferredFrame = time_.frameIndex;
            Log::Debug(LogEngine, "World {World} destroy deferred: {Error}; retrying each frame",
                       context.world->Name(), ErrorCodeName(finished.Error()));
        }

        return finished;
    }

    if (context.tickFailing) {
        EndTickFailureStreak(context);
    }

    if (context.destroyDeferred) {
        Log::Info(LogEngine, "World {World} destroyed after {Frames} deferred frames",
                  context.world->Name(), time_.frameIndex - context.destroyDeferredFrame);
    }

    UniquePtr<World> world = Move(context.world);
    auto removed = worlds_.TryRemoveAt(index);
    (void)removed;
    const bool trim = world->GcSchedule().trimMemory;
    world.Reset();
    // World 하나의 객체·저장소가 모두 반환됐다: 쥐고만 있는 메모리를 OS에 돌려준다(UE가 맵을 내린
    // 뒤 메모리를 줄이는 것에 대응 — GC 설계 18.11.6절). 그 World의 일정 설정으로 끈다.
    if (trim) {
        allocator_.TrimMemory();
    }

    return Result<void>::Success();
}

Result<void> Engine::DestroyWorld(World* world, EndPlayReason reason) noexcept {
    for (usize index = 0; index < worlds_.Size(); ++index) {
        if (worlds_[index].world.Get() != world) {
            continue;
        }

        // 이미 미룬 파괴면 먼저 정한 이유를 유지한다.
        if (!worlds_[index].pendingDestroy) {
            worlds_[index].endReason = reason;
        }

        if (deferWorldDestroy_) {
            worlds_[index].pendingDestroy = true;
            return Result<void>::Success();
        }

        return DestroyWorldNow(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void Engine::ProcessDeferred() noexcept {
    // 파괴 중(정리 hook)에 새로 미룬 파괴도 이번 5단계에서 끝낸다: 한 바퀴에 하나라도 파괴했으면
    // 다시 돈다. 이번 프레임에 시도해 실패한 것(외부 보유권)은 다시 시도하지 않는다 — 바퀴마다 하나
    // 이상 줄어드므로 끝난다.
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (usize index = worlds_.Size(); index > 0; --index) {
            WorldContext& candidate = worlds_[index - 1];
            if (!candidate.pendingDestroy || candidate.destroyAttemptFrame == time_.frameIndex) {
                continue;
            }

            candidate.destroyAttemptFrame = time_.frameIndex;
            if (DestroyWorldNow(index - 1)) {
                progressed = true;
                continue;
            }

            WarnLongDeferredDestroy(worlds_[index - 1]);
        }
    }
}

void Engine::WarnLongDeferredDestroy(WorldContext& context) noexcept {
    // 오래 남으면 사람이 봐야 한다(외부가 보유권을 놓지 않음). 한 번만 경고한다.
    const uint64 frames = time_.frameIndex - context.destroyDeferredFrame;
    if (!context.destroyWarned && frames > WorldDestroyWarnFrames) {
        context.destroyWarned = true;
        Log::Warning(LogEngine,
                     "World {World} destroy still deferred after {Frames} frames: {Error}; "
                     "something outside still holds its objects",
                     context.world->Name(), frames, ErrorCodeName(context.destroyError));
    }
}

void Engine::NoteWorldTick(WorldContext& context, const Result<void>& ticked) noexcept {
    if (ticked) {
        if (context.tickFailing) {
            EndTickFailureStreak(context);
        }

        return;
    }

    context.lastTickError = ticked.Error();
    if (context.tickFailing) {
        ++context.suppressedTickFailures;
        return;
    }

    context.tickFailing = true;
    context.suppressedTickFailures = 0;
    Log::Error(LogEngine, "World {World} tick failed: {Error}", context.world->Name(),
               ErrorCodeName(ticked.Error()));
}

void Engine::EndTickFailureStreak(WorldContext& context) noexcept {
    if (context.suppressedTickFailures != 0) {
        Log::Error(LogEngine,
                   "World {World} tick failed {Count} more times after the first failure "
                   "(last: {Error})",
                   context.world->Name(), context.suppressedTickFailures,
                   ErrorCodeName(context.lastTickError));
    }

    context.tickFailing = false;
    context.suppressedTickFailures = 0;
}

Result<void> Engine::RunFrame() noexcept {
    ROCKS_TRACE_CPU_SCOPE("Engine.Frame");
    if (state_ != EngineState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 동기 구간 안에서 프레임을 돌리면 게임 코드까지 동기 로드가 허락된다.
    if (inFrame_ || blockingAllowed_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const uint64 frameStart = platform::MonotonicNanoseconds();
    excludedNanoseconds_ = 0;
    inFrame_ = true;
    frameRunning_ = true;
    // hook은 Registry scope 없이 부른다(World 객체는 World::With가 자기 scope를 세운다). 엔진
    // Registry를 다루는 Subsystem·client 호출 구간에만 엔진 scope를 세운다.

    // 1) 이벤트 펌프.
    if (config_.hooks != nullptr) {
        ROCKS_TRACE_CPU_SCOPE("Engine.PumpEvents");
        config_.hooks->PumpEvents(*this);
    }

    // 2) 시간 갱신.
    const uint64 now = platform::MonotonicNanoseconds();
    const double measured = now > lastClock_ ? static_cast<double>(now - lastClock_) * 1.0e-9 : 0.0;
    lastClock_ = now;
    time_.deltaSeconds =
        config_.fixedFrameDeltaSeconds > 0.0 ? config_.fixedFrameDeltaSeconds : measured;
    ++time_.frameIndex;
    if (config_.publishProcessState) {
        Log::SetFrame(time_.frameIndex);
    }

    time_.realTimeSeconds += time_.deltaSeconds;
    time_.averageFrameSeconds = time_.frameIndex == 1
                                    ? time_.deltaSeconds
                                    : time_.averageFrameSeconds * 0.9 + time_.deltaSeconds * 0.1;

    // 2-1) 설정 sync 지점(ConfigSystem 5.3절): 큐에 쌓인 설정 변경·콘솔 명령을 프레임 시작 전에
    //      적용한다. 실패하면 값은 Sync 전 그대로이고 프레임은 계속한다(첫 오류를 돌려준다).
    Result<void> synced = Result<void>::Success();
    if (config_.settings != nullptr) {
        synced = config_.settings->Sync();
        if (!synced && !settingsSyncFailing_) {
            Log::Error(LogEngine, "Config sync failed at frame {Frame}: {Error}", time_.frameIndex,
                       ErrorCodeName(synced.Error()));
        }

        settingsSyncFailing_ = !synced;
    }

    // 3) 프레임 시작.
    if (config_.hooks != nullptr) {
        ROCKS_TRACE_CPU_SCOPE("Engine.BeginFrame");
        config_.hooks->BeginFrame(*this);
    }

    {
        ObjectAccessScope scope(objects_->OwnerAccess());
        // 3-1) 비동기 빌드의 끝난 결과를 Subsystem Tick 전에 프레임 예산 안에서 적용한다
        //      (Docs/Design/ProgressReporting 8장, UE FAssetCompilingManager::ProcessAsyncTasks).
        PendingWorkPumpParams pump;
        pump.timeBudgetNanoseconds = PendingWorkFrameBudgetNanoseconds;
        // 등록소 소유 스레드는 엔진 묶음을 시작한 로더 스레드다. 이 Engine이 다른 스레드에서
        // 돌면 WrongThread이므로 첫 실패를 한 번 알린다.
        if (pendingWork_ != nullptr) {
            ROCKS_TRACE_CPU_SCOPE("Engine.PendingWork");
            auto applied = pendingWork_->ApplyCompleted(pump);
            if (!applied && !pendingWorkFailing_) {
                Log::Warning(LogEngine,
                             "Pending work results could not be applied at frame {Frame}: "
                             "{Error}",
                             time_.frameIndex, ErrorCodeName(applied.Error()));
            }

            pendingWorkFailing_ = !applied;
        }

        for (usize index = 0; index < subsystems_.Count(); ++index) {
            ROCKS_TRACE_CPU_SCOPE("Engine.SubsystemFrameBegin");
            subsystems_.At(index)->OnFrameBegin(*this);
        }

        if (config_.client != nullptr) {
            ROCKS_TRACE_CPU_SCOPE("Engine.ClientTick");
            config_.client->OnEngineTick(*this);
        }
    }

    // 다른 스레드가 건 전체 수집 요청을 살아 있는 World에 나눠 준다(GC 설계 17.4절 — World 배열은
    // 게임 스레드만 돈다).
    if (platform::AtomicExchange<platform::MemoryOrder::AcquireRelease>(&fullCollectionRequested_,
                                                                        uint32{0}) != 0) {
        for (WorldContext& context : worlds_) {
            if (!context.pendingDestroy && context.world) {
                context.world->RequestFullCollection();
            }
        }
    }

    // 4) World Tick. hook이 World를 추가·파괴 요청해도 index로 다시 읽는다. 이 동안의
    // DestroyWorld는
    //    5단계로 미룬다.
    Result<void> outcome = Move(synced);
    const uint64 worldStart = platform::MonotonicNanoseconds();
    const uint64 excludedBeforeWorlds = excludedNanoseconds_;
    deferWorldDestroy_ = true;
    worldTicking_ = true;
    for (usize index = 0; index < worlds_.Size(); ++index) {
        // 비활성 World는 Tick하지 않는다(16.4절).
        if (worlds_[index].pendingDestroy || worlds_[index].world->Kind() == WorldKind::Inactive) {
            continue;
        }

        World* world = worlds_[index].world.Get();
        Result<void> ticked = Result<void>::Success();
        {
            LogContextScope scope("World", world->Name());
            ROCKS_TRACE_CPU_SCOPE("Engine.WorldTick");
            ticked = world->Tick(time_.deltaSeconds);
            // Tick 안에서 World가 추가돼 배열이 옮겨졌을 수 있어 index로 다시 읽는다.
            NoteWorldTick(worlds_[index], ticked);
        }

        if (!ticked && outcome) {
            outcome = Move(ticked);
        }
    }

    worldTicking_ = false;
    worldTickNanoseconds_ = platform::MonotonicNanoseconds() - worldStart -
                            (excludedNanoseconds_ - excludedBeforeWorlds);
    BlockRequestedStreaming();
    deferWorldDestroy_ = false;

    // 5) 지연 작업.
    inFrame_ = false;
    {
        ROCKS_TRACE_CPU_SCOPE("Engine.DeferredWork");
        ProcessDeferred();
    }

    inFrame_ = true;

    // 6) 프레임 끝.
    {
        ObjectAccessScope scope(objects_->OwnerAccess());
        for (usize index = 0; index < subsystems_.Count(); ++index) {
            ROCKS_TRACE_CPU_SCOPE("Engine.SubsystemFrameEnd");
            subsystems_.At(index)->OnFrameEnd(*this);
        }
    }

    if (config_.hooks != nullptr) {
        ROCKS_TRACE_CPU_SCOPE("Engine.EndFrame");
        config_.hooks->EndFrame(*this);
    }

    inFrame_ = false;
    frameRunning_ = false;
    const uint64 frameElapsed = platform::MonotonicNanoseconds() - frameStart;
    frameNanoseconds_ =
        frameElapsed > excludedNanoseconds_ ? frameElapsed - excludedNanoseconds_ : 0;
    if (config_.maxFrames != 0 && time_.frameIndex >= config_.maxFrames) {
        exitRequested_ = true;
        maxFramesReached_ = true;
    }

    return outcome;
}

void Engine::BlockRequestedStreaming() noexcept {
    // 편입 hook이 World를 더할 수 있어 index로 다시 읽는다.
    for (usize index = 0; index < worlds_.Size(); ++index) {
        if (worlds_[index].pendingDestroy) {
            continue;
        }

        World* world = worlds_[index].world.Get();
        const Optional<StreamingBlockScope> requested = world->RequestedStreamingBlock();
        if (!requested) {
            continue;
        }

        LogContextScope scope("World", world->Name());
        if (auto blocked = world->BlockTillStreamed(requested.Value()); !blocked) {
            Log::Warning(LogEngine, "World {World} could not wait for streaming cells: {Error}",
                         world->Name(), ErrorCodeName(blocked.Error()));
        }
    }
}

Result<void> Engine::Run() noexcept {
    if (state_ != EngineState::Running) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 프레임이나 동기 구간 안이면 RunFrame이 모두 Busy다. 엔진을 Stopping으로 두지 않게 먼저
    // 거절한다.
    if (inFrame_ || blockingAllowed_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Result<void> outcome = Result<void>::Success();
    SetEngineRunPhase(config_, platform::RunPhase::Running, EngineStageRun);
    while (!exitRequested_) {
        auto frame = RunFrame();
        if (!frame) {
            outcome = Move(frame);
            break;
        }
    }

    state_ = EngineState::Stopping;
    // 프레임 실패의 원인은 World Tick 실패 기록이 이미 남겼다.
    const char* reason = !outcome ? "FrameFailed" : maxFramesReached_ ? "MaxFrames" : "RequestExit";
    Log::Info(LogEngine, "Engine run finished after {Frames} frames: {Reason}", time_.frameIndex,
              reason);
    return outcome;
}

Result<void> Engine::Shutdown() noexcept {
    if (state_ == EngineState::Uninitialized || state_ == EngineState::Stopped ||
        state_ == EngineState::Failed) {
        return Result<void>::Success();
    }

    if (inFrame_ || blockingAllowed_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 초기화 중(Subsystem Initialize·client OnEngineStart와 초기화 실패 정리 — 그 안에서 불린
    // callback 포함)이나 종료 단계 안(Subsystem·hook·client의 종료 함수와 그 안에서 불린
    // callback)에서 부르면 Busy다 — 종료 단계를 돌면 바깥 호출(Initialize·Shutdown)이 쓰는
    // 상태(정리 중인 Subsystem·객체 Registry 등)를 지운다. 초기화 실패는 Initialize가 스스로
    // 정리한다.
    if (state_ == EngineState::Initializing || shutdownRunning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    shutdownRunning_ = true;
    auto running = MakeScopeExit([this]() noexcept { shutdownRunning_ = false; });
    // 종료 중에는 진단 명령이 반쯤 정리된 상태를 읽지 않게 먼저 푼다.
    UnbindConsoleCommands();
    if (state_ != EngineState::Stopping) {
        state_ = EngineState::Stopping;
    }

    // 재시도(앞 호출이 실패해 Stopping에 머묾)에서는 시작을 다시 알리지 않는다(단계 표시·filter
    // 확인도 첫 호출에서만).
    if (shutdownProgress_ == ShutdownNotStarted) {
        SetEngineRunPhase(config_, platform::RunPhase::Shutdown, EngineStageShutdown);
        WarnIfCrashFilterReplaced();
        Log::Info(LogEngine, "Engine shutting down with {Worlds} worlds after {Frames} frames",
                  static_cast<uint32>(worlds_.Size()), time_.frameIndex);
        // 비동기 빌드의 남은 일을 먼저 취소하고 안전해질 때까지 기다린다(Subsystem이 내려가기 전).
        // 등록소는 엔진 묶음의 것이라 이 Engine이 묶음의 마지막 사용자일 때만 한다 — 다른
        // Engine이나 호스트가 묶음을 쥐고 있으면 source는 그쪽에서 계속
        // 쓴다(Docs/Design/ProgressReporting 8장).
        if (pendingWork_ != nullptr && engineGroupStarted_ && attachedModules_ != nullptr &&
            attachedModules_->EngineGroupUsers() == 1) {
            // 등록소 Shutdown은 되돌리지 않는다. 이 Engine의 종료가 실패해 Stopping에 머무는
            // 동안 다른 Engine이 묶음에 들어오면 그 Engine에서 새 Register는 ShuttingDown이다
            // (드문 경로 — 이 Engine을 끝내면 묶음과 함께 새 등록소가 생긴다).
            pendingWork_->Shutdown();
        }
    }

    const char* failedStage = "ShutdownHooks";
    Result<void> outcome = RunShutdownHooksBeforeWorlds();
    if (initializedSteps_ >= StepClient) {
        // client 종료는 한 번만 부른다(재시도해도 다시 부르지 않도록 단계를 내린다).
        if (config_.client != nullptr) {
            ObjectAccessScope scope(objects_->OwnerAccess());
            config_.client->OnEngineShutdown(*this);
        }

        initializedSteps_ = StepSubsystems;
    }

    // 나중에 만든 World부터 파괴한다.
    while (worlds_.Size() != 0) {
        auto destroyed = DestroyWorldNow(worlds_.Size() - 1);
        if (!destroyed) {
            LogShutdownFailure("Worlds", destroyed.Error());
            return destroyed;
        }
    }

    // World가 모두 없어졌으므로 빌려준 GC scheduler를 끝낸다(GC 설계 17.4절).
    if (auto stopped = StopGcScheduler(); !stopped) {
        LogShutdownFailure("GcScheduler", stopped.Error());
        return stopped;
    }

    // 진행 중인 GPU 프레임·비동기 작업 완료(계획 3.2절 "GPU fence·audio epoch·physics step 완료").
    if (shutdownProgress_ < ShutdownWorkCompleted) {
        if (initializedSteps_ >= StepSubsystems) {
            ObjectAccessScope scope(objects_->OwnerAccess());
            for (usize index = subsystems_.Count(); index > 0; --index) {
                KeepFirst(outcome, failedStage,
                          subsystems_.At(index - 1)->CompleteInFlightWork(*this),
                          "CompleteInFlightWork");
            }
        }

        if (config_.hooks != nullptr) {
            KeepFirst(outcome, failedStage, config_.hooks->CompleteInFlightWork(*this),
                      "CompleteInFlightWork");
        }

        shutdownProgress_ = ShutdownWorkCompleted;
    }

    if (initializedSteps_ >= StepSubsystems) {
        ObjectAccessScope scope(objects_->OwnerAccess());
        // 정리 중·뒤의 창은 계약 키를 보지 않는다(16.7절).
        outerObjects_.Clear();
        subsystems_.Deinitialize(*this);
        initializedSteps_ = StepObjects;
    }

    const char* closeStage = failedStage;
    auto closedAfter = CloseAfterSubsystems(closeStage);
    KeepFirst(outcome, failedStage, Move(closedAfter), closeStage);
    // 남은 수는 Registry를 닫기 전에 센다(닫은 뒤에는 0이다).
    if (!outcome) {
        LogShutdownFailure(failedStage, outcome.Error());
    }

    if (objects_) {
        auto closed = objects_->Shutdown(objects_->OwnerAccess());
        if (!closed) {
            // 기존 실패 처리(Stopping에 머물고 오류 반환) 전에 남은 수와 함께 한 번 기록한다.
            LogShutdownFailure("ObjectRegistry", closed.Error());
            return closed;
        }

        objects_.Reset();
    }

    // World·게임 타입은 Unregister하지 않는다 — 게임이 토큰을 버린 native 파생이 리플렉션 base의
    // dependent로 남아 Unregister가 Busy로 멈춘다. ModuleRegistration 파괴로 붙잡은 lease만 놓고
    // TypeRegistry::Shutdown이 남은 레코드를 dependent 순서로 반납한다. 모듈 타입 등록기는 그 전에
    // 떼어 모듈별 기록을 놓는다(Docs/Design/ModuleLoader 3.11절).
    modules_.Reset();
    DetachModuleTypes();
    if (types_) {
        auto closed = types_->Shutdown();
        if (!closed) {
            LogShutdownFailure("TypeRegistry", closed.Error());
            return closed;
        }

        types_.Reset();
    }

    // 엔진 이름 pool은 마지막에 닫는다(31.2절 — Registry·World가 모두 닫혔다).
    if (names_) {
        if (auto closed = names_->Shutdown(); !closed) {
            LogShutdownFailure("NamePool", closed.Error());
            return closed;
        }

        names_.Reset();
    }

    // 바깥 pool은 닫지 않는다(소유자 몫 — 31.2절).
    activeNames_ = nullptr;

    // 바깥 사전은 결합을 풀지 않는다(소유자 몫 — TagDictionary 7절).
    activeTags_ = nullptr;
    if (tags_) {
        tags::UnbindNativeTags(*tags_);
        tags_.Reset();
    }

    initializedSteps_ = 0;
    shutdownProgress_ = ShutdownNotStarted;
    state_ = EngineState::Stopped;
    SetEngineRunPhase(config_, platform::RunPhase::Shutdown, EngineStageStopped);

    Log::Info(LogEngine, "Engine shut down");
    return outcome;
}

Result<void> Engine::AttachModuleTypes() noexcept {
    ModuleLoader* loader = config_.modules;
    if (loader == nullptr) {
        Log::Error(LogEngine, "EngineConfig::modules is required: pass the process module loader "
                              "(Docs/Design/ModuleLoader section 3.11)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto registrations =
        UniquePtr<ModuleTypeRegistrations>::TryMake(allocator_, *types_, allocator_);
    if (!registrations) {
        return Result<void>::Failure(registrations.Error());
    }

    moduleTypes_ = Move(registrations.Value());
    const ModuleLoadReport attached = loader->AttachTypeRegistrar(*moduleTypes_);
    if (!attached.IsOk()) {
        Log::Error(LogEngine,
                   "Module reflection types could not be registered: {Module} failed at {Stage}: "
                   "{Message}",
                   StringView(attached.failed), StringView(attached.stage),
                   StringView(attached.message));
        return Result<void>::Failure(attached.error != ErrorCode::None ? attached.error
                                                                       : ErrorCode::WrongThread);
    }

    attachedModules_ = loader;
    // 엔진 단계(PreDefault·Default·PostDefault) 모듈을 시작한다. 등록기가 붙어 있으므로 각 모듈의
    // 타입은 Startup 직전에 등록된다. 이미 다른 Engine이 시작했으면 사용자 수만 는다.
    ModuleLoadReport started;
    {
        ModuleStartProgress progress(*loader, allocator_);
        started = loader->StartEngineGroup();
    }

    if (!started.IsOk()) {
        Log::Error(LogEngine,
                   "Engine modules could not start ({Code}): {Module} failed at {Stage}: {Message}",
                   ModuleLoadCodeName(started.code), StringView(started.failed),
                   StringView(started.stage), StringView(started.message));
        return Result<void>::Failure(
            started.error != ErrorCode::None ? started.error : ErrorCode::DependencyFailed);
    }

    engineGroupStarted_ = true;
    // 대기 작업 등록소는 엔진 묶음의 Engine 모듈이 올린 호스트 서비스다(Docs/Design/
    // ProgressReporting 8장 — 같은 로더의 Engine·호스트가 모두 같은 등록소를 쓴다).
    // Engine 모듈이 없는 로더 표(시험의 사용자 정의 표)에는 없다 — 알리고 등록소 없이 돈다.
    pendingWork_ = loader->Services().Find<PendingWorkRegistry>();
    if (pendingWork_ == nullptr) {
        Log::Warning(LogEngine,
                     "The module loader has no pending work registry (the Engine module is not in "
                     "its module table); async build results are not applied by this engine");
    }

    return Result<void>::Success();
}

Result<void> Engine::StartPostEngineInitModules() noexcept {
    ModuleLoadReport started;
    {
        ModuleStartProgress progress(*attachedModules_, allocator_);
        started = attachedModules_->StartPhase(LoadingPhase::PostEngineInit);
    }

    if (!started.IsOk()) {
        Log::Error(LogEngine,
                   "PostEngineInit modules could not start ({Code}): {Module} failed at {Stage}: "
                   "{Message}",
                   ModuleLoadCodeName(started.code), StringView(started.failed),
                   StringView(started.stage), StringView(started.message));
        return Result<void>::Failure(
            started.error != ErrorCode::None ? started.error : ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

void Engine::DetachModuleTypes() noexcept {
    if (attachedModules_ != nullptr) {
        // 엔진 묶음을 먼저 놓는다(마지막 Engine이면 엔진 묶음 모듈의 Shutdown 뒤 그 타입을 모든
        // 등록기에서 되돌린다). 그다음 이 Engine의 등록기에 남은 등록(앞 묶음 모듈)을 되돌린다.
        // 마지막 사용자면 묶음과 함께 등록소도 파괴되므로 먼저 놓는다.
        pendingWork_ = nullptr;
        if (engineGroupStarted_) {
            attachedModules_->ShutdownEngineGroup();
            engineGroupStarted_ = false;
        }

        if (moduleTypes_) {
            attachedModules_->DetachTypeRegistrar(*moduleTypes_);
        }

        attachedModules_ = nullptr;
    }

    moduleTypes_.Reset();
}

Result<void> Engine::StopGcScheduler() noexcept {
    if (!gcScheduler_) {
        return Result<void>::Success();
    }

    auto stopped = gcScheduler_->Shutdown();
    if (!stopped) {
        return stopped;
    }

    gcScheduler_.Reset();
    return Result<void>::Success();
}

void Engine::RequestFullCollection() noexcept {
    platform::AtomicStore<platform::MemoryOrder::Release>(&fullCollectionRequested_, uint32{1});
}

Result<void> Engine::RunShutdownHooksBeforeWorlds() noexcept {
    if (shutdownProgress_ >= ShutdownBlocked) {
        return Result<void>::Success();
    }

    // 신규 요청 차단(계획 3.2절 첫 단계). Subsystem은 역순, 그다음 실행 파일 hook이다.
    if (initializedSteps_ >= StepSubsystems) {
        ObjectAccessScope scope(objects_->OwnerAccess());
        for (usize index = subsystems_.Count(); index > 0; --index) {
            subsystems_.At(index - 1)->BeginShutdown(*this);
        }
    }

    if (config_.hooks != nullptr) {
        config_.hooks->BeginShutdown(*this);
    }

    shutdownProgress_ = ShutdownBlocked;
    return Result<void>::Success();
}

Result<void> Engine::CloseAfterSubsystems(const char*& failedStage) noexcept {
    Result<void> outcome = Result<void>::Success();
    // 최종 GC와 그 GC가 만든 정리 작업(Retire·backend 회수)을 둘 다 없어질 때까지 반복한다.
    bool closed = false;
    for (uint32 pass = 0; pass < MaxShutdownCollectPasses; ++pass) {
        uint64 reclaimed = 0;
        if (objects_) {
            auto collected = objects_->Collect(objects_->OwnerAccess());
            if (!collected) {
                KeepFirst(outcome, failedStage, Result<void>::Failure(collected.Error()),
                          "Collect");
                break;
            }

            const GcReport& report = collected.Value();
            reclaimed = report.reclaimed;
            Log::Debug(LogEngine,
                       "Engine GC pass {Pass} reclaimed {Reclaimed} of {Examined} examined objects "
                       "in {Microseconds} us",
                       pass + 1, report.reclaimed, report.examined,
                       report.durationNanoseconds / 1000);
        }

        uint64 drained = 0;
        if (config_.hooks != nullptr) {
            auto cleaned = config_.hooks->DrainShutdownCleanup(*this);
            if (cleaned) {
                drained = cleaned.Value();
            } else {
                KeepFirst(outcome, failedStage, Result<void>::Failure(cleaned.Error()),
                          "DrainShutdownCleanup");
            }
        }

        if (reclaimed == 0 && drained == 0) {
            closed = true;
            break;
        }
    }

    if (!closed) {
        KeepFirst(outcome, failedStage, Result<void>::Failure(ErrorCode::Busy), "Closure");
    }

    // owner·retire·queue closure 확인 → 전용 실행기 종료. 앞 단계가 실패해도 건너뛰지 않는다.
    if (config_.hooks != nullptr) {
        KeepFirst(outcome, failedStage, config_.hooks->VerifyShutdownClosure(*this),
                  "VerifyShutdownClosure");
        KeepFirst(outcome, failedStage, config_.hooks->StopExecutors(*this), "StopExecutors");
    }

    return outcome;
}

void Engine::LogShutdownFailure(const char* stage, ErrorCode error) const noexcept {
    uint32 pending = 0;
    for (const WorldContext& context : worlds_) {
        pending += context.pendingDestroy ? 1u : 0u;
    }

    const uint32 liveObjects = objects_ ? objects_->Stats().liveObjects : 0u;
    Log::Error(LogEngine,
               "Engine shutdown failed at {Stage}: {Error} ({Worlds} worlds, {PendingDestroys} "
               "pending destroys, {LiveObjects} live objects)",
               stage, ErrorCodeName(error), static_cast<uint32>(worlds_.Size()), pending,
               liveObjects);
}

bool Engine::IsExitPending() noexcept {
    return exitRequested_ || (config_.hooks != nullptr && config_.hooks->IsExitPending(*this));
}

void Engine::ResumeAfterStop(uint64 stoppedNanoseconds) noexcept {
    ExcludeElapsedTime(stoppedNanoseconds);
    if (config_.hooks != nullptr) {
        config_.hooks->OnExecutionResumed(*this);
    }
}

EngineStats Engine::Stats() const noexcept {
    EngineStats stats;
    stats.worlds = static_cast<uint32>(worlds_.Size());
    stats.subsystems = static_cast<uint32>(subsystems_.Count());
    stats.frameNanoseconds = frameNanoseconds_;
    stats.worldTickNanoseconds = worldTickNanoseconds_;
    for (const WorldContext& context : worlds_) {
        stats.pendingWorldDestroys += context.pendingDestroy ? 1u : 0u;
    }

    return stats;
}

} // namespace rocks
