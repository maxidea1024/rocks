#include "../Private/Shell/ShellTryoutSettings.h"

#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Config/ConfigSnapshot.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <HostConfig/HostSettings.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// Tryout 설정 문맥 시험이다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md 39.3절 4 ES4b
// 세부 2–4, 시험 목록 개정 16): boot 함수가 없으면 Info 뒤 문맥 없이 fn을 그대로 부름, 셸 설정
// 문맥이 없는데 boot 함수가 있으면 Error 뒤 boot를 부르지 않음, boot 실패는 거짓, boot 성공은 셸
// 스레드를 셸 문맥에 둔 채 둘째 HostSettings를 세우고 Run 안에서 Tryout 문맥의 동적 등록·Sync를
// 같은 범위에서 보며 끝나면 셸 문맥의 최신 snapshot으로 돌아옴.
namespace shell_tryout_settings_tests_file {

using namespace rocks;
using namespace rocks::editor;

namespace {

// 셸 설정 문맥의 Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId TryoutSettingsShellContext{0x5354525953455454ull, 1};
// 셸 문맥에 등록하는 동적 변수와 그 기본값이다.
constexpr StringView TryoutSettingsShellVar = "game.tryout_settings_shell";
constexpr StringView TryoutSettingsShellValue = "1";
constexpr int32 TryoutSettingsShellNumber = 1;
// Tryout 문맥에 Run 안에서 등록하는 동적 변수와 그 기본값이다.
constexpr StringView TryoutSettingsLaneVar = "game.tryout_settings_lane";
constexpr StringView TryoutSettingsLaneValue = "9";
constexpr int32 TryoutSettingsLaneNumber = 9;
// 읽지 못했을 때의 값이다.
constexpr int32 TryoutSettingsMissing = -1;
// 기대하는 로그다.
constexpr StringView TryoutSettingsNoBootInfo = "Tryout runs without its own settings context";

// 초기화한 셸 설정 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct TryoutSettingsShellScene {
    TryoutSettingsShellScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, TryoutSettingsShellContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~TryoutSettingsShellScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

// boot 함수의 상태다(부른 수, 거짓을 돌려줄지).
struct TryoutSettingsBootProbe {
    uint32 calls = 0;
    // 마지막 부트가 받은 대입 수다.
    uint32 assignments = 0;
    bool fail = false;
};

// 시험 boot 함수다: 둘째 호스트 문맥(processDefault 거짓)으로 Initialize·CompleteStartup한다.
bool BootTryoutSettingsProbe(HostSettings& settings, Span<const ShellSettingAssignment> assignments,
                             void* state) noexcept {
    auto* probe = static_cast<TryoutSettingsBootProbe*>(state);
    ++probe->calls;
    probe->assignments = static_cast<uint32>(assignments.Size());
    if (probe->fail) {
        return false;
    }

    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.processDefault = false;
    if (!settings.Initialize(options)) {
        return false;
    }

    // 호스트(StrataSettings)와 같이 봉인 전에 Session 층으로 넣는다.
    for (const ShellSettingAssignment& assignment : assignments) {
        if (!settings.Context().AddAssignment(config::ConfigLayer::Session, "probe",
                                              assignment.target, assignment.value)) {
            return false;
        }
    }

    return settings.CompleteStartup().IsOk();
}

// EditorFramework Info·Error 로그를 센다.
class TryoutSettingsLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error) {
            ++errors;
        } else if (event.level == LogLevel::Info && event.category == "EditorFramework" &&
                   event.message == TryoutSettingsNoBootInfo) {
            ++noBootInfos;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 errors = 0;
    uint32 noBootInfos = 0;
};

// 수동 로그 체계 하나와 그 sink다.
struct TryoutSettingsLogs {
    TryoutSettingsLogs() noexcept : logs(allocator, MakeConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    SystemAllocator allocator;
    TryoutSettingsLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 이 스레드에 묶인 snapshot에서 index 동적 변수를 읽는다(묶음이 없으면 TryoutSettingsMissing).
int32 ReadBoundTryoutSettingsVar(cvar::Index index) noexcept {
    const config::ConfigSnapshot* bound = config::detail::CurrentBinding().snapshot;
    return bound != nullptr ? cvar::ReadDynamic<int32>(*bound, index, TryoutSettingsMissing)
                            : TryoutSettingsMissing;
}

// name 동적 변수(Int32, 기본값 value)를 context에 등록한다.
Result<cvar::Index> RegisterTryoutSettingsVar(config::ConfigContext& context, StringView name,
                                              StringView value) noexcept {
    config::DynamicVarDefinition definition;
    definition.name = name;
    definition.help = "Tryout settings test";
    definition.type = config::ConsoleValueType::Int32;
    definition.defaultValue = value;
    return context.RegisterDynamic(definition);
}

} // namespace

TEST(ShellTryoutSettings_WithoutBootRunsWithoutContext) {
    TryoutSettingsShellScene scene;
    TryoutSettingsLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(), ShellTryoutSettingsBoot{});
    CHECK(settings.Boot());
    CHECK(settings.Context() == nullptr);
    bool ran = false;
    settings.Run([&ran]() noexcept { ran = true; });
    CHECK(ran);
    (void)logs.logs.Pump();
    CHECK(logs.sink.noBootInfos == 1);
    CHECK(logs.sink.errors == 0);
}

TEST(ShellTryoutSettings_BootWithoutShellSettingsIsError) {
    TryoutSettingsShellScene scene;
    TryoutSettingsLogs logs;
    REQUIRE(logs.started);
    LogInstallScope installed(logs.logs);
    TryoutSettingsBootProbe probe;
    ShellTryoutSettings settings(scene.allocator, nullptr,
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    CHECK(settings.Boot());
    CHECK(settings.Context() == nullptr);
    CHECK(probe.calls == 0);
    (void)logs.logs.Pump();
    CHECK(logs.sink.errors == 1);
}

TEST(ShellTryoutSettings_BootFailureReturnsFalse) {
    TryoutSettingsShellScene scene;
    TryoutSettingsBootProbe probe;
    probe.fail = true;
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(),
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    CHECK(!settings.Boot());
    CHECK(settings.Context() == nullptr);
    CHECK(probe.calls == 1);
}

TEST(ShellTryoutSettings_RunFollowsTryoutAndReturnsToShell) {
    TryoutSettingsShellScene scene;
    auto shellVar =
        RegisterTryoutSettingsVar(*scene.config, TryoutSettingsShellVar, TryoutSettingsShellValue);
    REQUIRE(shellVar);
    REQUIRE(scene.config->Sync());
    CHECK(ReadBoundTryoutSettingsVar(shellVar.Value()) == TryoutSettingsShellNumber);

    TryoutSettingsBootProbe probe;
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(),
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    REQUIRE(settings.Boot());
    config::ConfigContext* tryout = settings.Context();
    REQUIRE(tryout != nullptr);
    CHECK(tryout != scene.config.Get());
    // boot의 게시(Initialize·CompleteStartup)가 셸 스레드를 Tryout 문맥에 묶지 않았다.
    CHECK(config::detail::CurrentBinding().snapshot == scene.config->Acquire().Get());

    bool ran = false;
    settings.Run([&]() noexcept {
        ran = true;
        CHECK(config::detail::CurrentBinding().snapshot == tryout->Acquire().Get());
        // 범위 안 동적 등록(Sparks @cvar 꼴)이 같은 범위에서 바로 보인다(39.3절 4 세부 4 개정 16).
        auto laneVar =
            RegisterTryoutSettingsVar(*tryout, TryoutSettingsLaneVar, TryoutSettingsLaneValue);
        REQUIRE(laneVar);
        CHECK(ReadBoundTryoutSettingsVar(laneVar.Value()) == TryoutSettingsLaneNumber);
        REQUIRE(tryout->Sync());
        CHECK(config::detail::CurrentBinding().snapshot == tryout->Acquire().Get());
        // 셸 문맥의 Sync는 Tryout 묶음을 바꾸지 않는다.
        REQUIRE(scene.config->Sync());
        CHECK(config::detail::CurrentBinding().snapshot == tryout->Acquire().Get());
    });
    CHECK(ran);
    CHECK(config::detail::CurrentBinding().snapshot == scene.config->Acquire().Get());
    CHECK(ReadBoundTryoutSettingsVar(shellVar.Value()) == TryoutSettingsShellNumber);

    settings.Release();
    CHECK(settings.Context() == nullptr);
    CHECK(probe.calls == 1);
}

TEST(ShellTryoutSettings_AssignmentsReachBootValues) {
    // 셸이 준 Session 대입은 봉인 전에 들어가 부팅 값(`script.program_file` — ScriptRuntime 35장
    // 32.93절 f-D1, 설계 리뷰 M1)으로 Tryout 문맥에 보인다. 대입 없는 Boot는 그 값을 두지 않는다.
    TryoutSettingsShellScene scene;
    TryoutSettingsBootProbe probe;
    ShellTryoutSettings settings(scene.allocator, scene.config.Get(),
                                 ShellTryoutSettingsBoot{&BootTryoutSettingsProbe, &probe});
    constexpr StringView ProgramFile = "C:/Games/Cave/out/windows-caveeditor-debug/Sparks/"
                                       "Program.sparkprogram.json";
    const ShellSettingAssignment assignments[] = {{"script.program_file", ProgramFile}};
    REQUIRE(settings.Boot(Span<const ShellSettingAssignment>(assignments)));
    CHECK(probe.assignments == 1);
    config::ConfigContext* tryout = settings.Context();
    REQUIRE(tryout != nullptr);
    String dump(scene.allocator);
    REQUIRE(tryout->DumpConsoleValues(dump, true));
    CHECK(dump.View().Contains("script.program_file"));
    CHECK(dump.View().Contains(ProgramFile));

    REQUIRE(settings.Boot());
    CHECK(probe.assignments == 0);
    REQUIRE(settings.Context() != nullptr);
    dump.Clear();
    REQUIRE(settings.Context()->DumpConsoleValues(dump, true));
    CHECK(!dump.View().Contains("script.program_file"));
    settings.Release();
}

} // namespace shell_tryout_settings_tests_file
