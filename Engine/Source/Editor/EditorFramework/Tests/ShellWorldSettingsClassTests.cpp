#include "../Private/Shell/ShellWorldSettingsClass.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 셸 프로젝트 WorldSettings 클래스 시험이다(Docs/Design/RocksStrata 41.3절 4·41.2절 D3): 설정
// 값을 풀어 쓰고, 풀지 못하면 원인 Error 하나 뒤 WorldSettings로 계속한다(시작 실패가 아니다).
namespace rocks::editor {

namespace {

// EditorFramework 범주 Error를 센다(조용한 대체 금지 — 원인 로그 확인).
class ShellWorldSettingsClassErrorSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Error && event.category == "EditorFramework") {
            ++errors;
        }

        return Result<void>::Success();
    }

    uint32 errors = 0;
};

// 시험 동안 Manual 로그 체계에 sink를 붙인다.
struct ShellWorldSettingsClassLogs {
    explicit ShellWorldSettingsClassLogs(Allocator& allocator) noexcept
        : logs(allocator, MakeConfig()) {
        ready = logs.AddSink(sink) && logs.Start();
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Trace;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return sink.errors;
    }

    ShellWorldSettingsClassErrorSink sink;
    LogSystem logs;
    bool ready = false;
};

// World 타입과 시험 WorldSettings 파생(ArenaWorldSettings·AbstractWorldSettings)을 담은 Registry와
// WorldClasses 절을 등록한 설정 문맥(값 className — 비면 절만)이다.
struct ShellWorldSettingsClassHost {
    explicit ShellWorldSettingsClassHost(StringView className) noexcept
        : types(allocator), modules(types, allocator) {
        ready = RegisterWorldTypes(modules).IsOk() &&
                generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                GeneratedType<WorldClassesSettings>::Register(settings.types).IsOk() &&
                settings.Context().RegisterSettings<WorldClassesSettings>().IsOk();
        if (ready && !className.IsEmpty()) {
            StringBuilder<> text(allocator);
            ready = text.TryAppendFormat(
                        R"({{ "WorldClasses": {{ "worldSettingsClass": "{}" }} }})", className) &&
                    settings.Context()
                        .AddLayerText(config::ConfigLayer::Project, "test", "Engine", "<test>",
                                      text.View())
                        .IsOk();
        }

        ready = ready && settings.Context().Sync().IsOk();
    }

    ~ShellWorldSettingsClassHost() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::config::ConfigFixture settings;
    bool ready = false;
};

} // namespace

// 설정 문맥이 없거나 값이 비면 WorldSettings, 도구 이름이면 그 클래스다(실패 아님).
TEST(ShellWorldSettingsClass_ResolvesProjectValue) {
    ShellWorldSettingsClassHost empty({});
    REQUIRE(empty.ready);
    ShellWorldSettingsClass worldSettings(empty.allocator);
    CHECK(worldSettings.Type() == ObjectTypeIdOf<WorldSettings>());
    worldSettings.Resolve(empty.types, nullptr);
    CHECK(worldSettings.Type() == ObjectTypeIdOf<WorldSettings>() && !worldSettings.Failed());
    worldSettings.Resolve(empty.types, &empty.settings.Context());
    CHECK(worldSettings.Type() == ObjectTypeIdOf<WorldSettings>() && !worldSettings.Failed());

    ShellWorldSettingsClassHost arena("ArenaWorldSettings");
    REQUIRE(arena.ready);
    worldSettings.Resolve(arena.types, &arena.settings.Context());
    CHECK(worldSettings.Type() == ObjectTypeIdOf<world_fixture::ArenaWorldSettings>());
    CHECK(!worldSettings.Failed());
}

// 미등록·추상 클래스는 원인 Error 하나 뒤 WorldSettings로 계속한다(UE LoadEngineClass와 같다).
TEST(ShellWorldSettingsClass_FallsBackWithError) {
    for (const StringView name : {StringView("NoSuchWorldSettings"),
                                  StringView("AbstractWorldSettings"), StringView("Actor")}) {
        ShellWorldSettingsClassHost host(name);
        REQUIRE(host.ready);
        ShellWorldSettingsClassLogs logs(host.allocator);
        REQUIRE(logs.ready);
        LogInstallScope installed(logs.logs);
        ShellWorldSettingsClass worldSettings(host.allocator);
        worldSettings.Resolve(host.types, &host.settings.Context());
        CHECK(worldSettings.Failed());
        CHECK(worldSettings.Type() == ObjectTypeIdOf<WorldSettings>());
        CHECK(logs.Errors() == 1);
    }
}

} // namespace rocks::editor
