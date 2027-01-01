#pragma once

// 지형 World 시험 공용 틀이다(Docs/Design/Terrain 12.1절 — TN2b 이후 Actor·component 시험):
// World·Terrain 타입과 이름 pool을 갖춘 편집 World, 지형 로그 수 세기, 파괴 회수.
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Platform/Fatal.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test {

// 지형 로그(category "Terrain")의 Info·Warning·Error 수를 센다. 지형 도구 로그(category
// "TerrainTools" — World 병합 처리 시험)는 따로 세고, 마지막 도구 Warning·Error의 렌더된 글을
// 둔다(거부 이유·실패 원인 글 시험 — 버퍼보다 길면 앞부분만).
class TerrainTestLogCounter final : public RuntimeLogSink {
public:
    static constexpr usize WarningTextCapacity = 512;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == StringView("TerrainTools")) {
            if (event.level == LogLevel::Warning) {
                ++toolWarnings;
                lastToolWarningBytes = CopyText(event.message, lastToolWarning);
            } else if (event.level == LogLevel::Error) {
                ++toolErrors;
                lastToolErrorBytes = CopyText(event.message, lastToolError);
            }

            return Result<void>::Success();
        }

        if (event.category != StringView("Terrain")) {
            return Result<void>::Success();
        }

        if (event.level == LogLevel::Info) {
            ++infos;
        } else if (event.level == LogLevel::Warning) {
            ++warnings;
        } else if (event.level == LogLevel::Error) {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 infos = 0;
    uint32 warnings = 0;
    uint32 errors = 0;
    uint32 toolWarnings = 0;
    uint32 toolErrors = 0;
    char lastToolWarning[WarningTextCapacity] = {};
    usize lastToolWarningBytes = 0;
    char lastToolError[WarningTextCapacity] = {};
    usize lastToolErrorBytes = 0;

private:
    // message의 앞 WarningTextCapacity byte까지를 out에 옮기고 옮긴 byte 수를 돌려준다.
    static usize CopyText(StringView message, char (&out)[WarningTextCapacity]) noexcept {
        const usize bytes =
            message.ByteCount() < WarningTextCapacity ? message.ByteCount() : WarningTextCapacity;
        for (usize index = 0; index < bytes; ++index) {
            out[index] = message.Data()[index];
        }

        return bytes;
    }
};

// 시험 동안 Manual LogSystem에 counter를 붙여 전역 대상으로 설치한다.
struct TerrainTestLogs {
    TerrainTestLogs() noexcept
        : logs(allocator, MakeConfig()), installed(StartedLogs(logs, counter)) {
    }

    static LogSystem& StartedLogs(LogSystem& system, TerrainTestLogCounter& sink) noexcept {
        if (!system.Start() || !system.AddSink(sink)) {
            platform::Fatal("Manual log system did not start");
        }

        return system;
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Infos() noexcept {
        (void)logs.Pump();
        return counter.infos;
    }

    uint32 Warnings() noexcept {
        (void)logs.Pump();
        return counter.warnings;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return counter.errors;
    }

    uint32 ToolWarnings() noexcept {
        (void)logs.Pump();
        return counter.toolWarnings;
    }

    uint32 ToolErrors() noexcept {
        (void)logs.Pump();
        return counter.toolErrors;
    }

    // 마지막 지형 도구 Warning의 렌더된 글이다(다음 Pump까지 유효).
    StringView LastToolWarning() noexcept {
        (void)logs.Pump();
        return StringView(counter.lastToolWarning, counter.lastToolWarningBytes);
    }

    // 마지막 지형 도구 Error의 렌더된 글이다(다음 Pump까지 유효).
    StringView LastToolError() noexcept {
        (void)logs.Pump();
        return StringView(counter.lastToolError, counter.lastToolErrorBytes);
    }

    SystemAllocator allocator;
    TerrainTestLogCounter counter;
    LogSystem logs;
    LogInstallScope installed;
};

// World·WorldIntegration·Terrain 타입과 이름 pool을 갖춘 World다(기본 편집 World).
// withSubsystem이면 지형 색인 TerrainWorldSubsystem을 넣는다(모듈 catalog 대신 WorldDesc — 2.7절
// TN2c1). withNames가 거짓이면 World에 이름 pool을 넘기지 않는다(pool 없는 경로 시험 — names는 따로
// 쓸 수 있다). settings는 World 설정 문맥이다(WorldDesc::settings — 없으면 nullptr, World보다 오래
// 살아야 한다). firstSubsystem은 지형 색인 앞에 넣을 subsystem이다(충돌 시험의
// PhysicsWorldSubsystem::Type() — 없으면 nullptr). scheduler는 World의 작업 스레드다(없으면 그 일을
// 게임 스레드가 한다, World보다 오래 살아야 한다). Ready가 World를 초기화한다.
struct TerrainTestWorld {
    static constexpr uint64 ContextHigh = 0x5445524143544f52ull;

    explicit TerrainTestWorld(WorldKind kind = WorldKind::Editor, bool withSubsystem = true,
                              bool withNames = true,
                              rocks::config::ConfigContext* settings = nullptr,
                              const WorldSubsystemType* firstSubsystem = nullptr,
                              WorkerScheduler* scheduler = nullptr) noexcept
        : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterWorldIntegrationTypes(modules).IsOk() &&
                     RegisterTerrainTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "TerrainTests";
        desc.context = {ContextHigh, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        usize subsystemCount = 0;
        if (firstSubsystem != nullptr) {
            subsystemTypes[subsystemCount++] = *firstSubsystem;
        }

        if (withSubsystem) {
            subsystemTypes[subsystemCount++] = TerrainWorldSubsystem::Type();
        }

        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, subsystemCount);

        desc.objects.names = withNames ? &names : nullptr;
        desc.settings = settings;
        desc.gcScheduler = scheduler;
        auto created = UniquePtr<World>::TryMake(allocator, worldGate, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~TerrainTestWorld() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Ready() noexcept {
        return registered && world && world->Initialize().IsOk();
    }

    Name Intern(const char* text) noexcept {
        auto made = names.TryIntern(text);
        return made ? made.Value() : Name{};
    }

    // 지형 색인이다(없는 World는 nullptr).
    TerrainWorldSubsystem* Subsystem() noexcept {
        return world ? world->GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    }

    SystemAllocator allocator;
    // World의 할당을 실패시킨다(평소에는 그대로 통과한다).
    NFailAllocator worldGate{allocator};
    WorldSubsystemType subsystemTypes[2] = {};
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
    UniquePtr<World> world;
};

// 파괴 요청한 객체를 회수할 때까지 수집한다(진행 중 표시는 취소하고 남은 단계를 끝낸 뒤 돈다).
inline bool TerrainTestCollect(World& world) noexcept {
    ObjectRegistry& objects = world.Objects();
    if (objects.CollectionPhase() == GcPhase::Marking &&
        !objects.CancelCollection(world.Access())) {
        return false;
    }

    for (uint32 attempt = 0; attempt < 64 && objects.CollectionPhase() != GcPhase::Idle;
         ++attempt) {
        if (!objects.StepCollection(world.Access(), GcBudget{1u << 20, 0})) {
            return false;
        }
    }

    for (uint32 attempt = 0; attempt < 8; ++attempt) {
        auto collected = objects.Collect(world.Access());
        if (!collected) {
            return false;
        }

        if (collected.Value().reclaimed == 0) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::test
