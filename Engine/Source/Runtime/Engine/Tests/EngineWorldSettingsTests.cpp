#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Engine/Engine.h>
#include <TestSupport/Test.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 프로젝트 WorldSettings 클래스 해석 시험이다(Docs/Design/WorldSettings 2.6절): Engine이 시작 때
// WorldClassesSettings::worldSettingsClass를 한 번 해석해 CreateWorld 기본값으로 쓴다. 파생 아님·
// 추상은 InvalidArgument, 없는 이름은 NotFound로 시작이 실패한다(기본 클래스로 대신하지 않는다).
using namespace rocks;
namespace engine_world_settings_tests_file {

namespace {

Result<void> RegisterSettingsFixtures(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

// 설정 문맥(값 className — 비면 절만 등록)으로 엔진을 시작해 본다.
struct ClassHost {
    explicit ClassHost(StringView className, bool section = true) noexcept {
        if (section) {
            ready = GeneratedType<WorldClassesSettings>::Register(settings.types).IsOk() &&
                    settings.Context().RegisterSettings<WorldClassesSettings>().IsOk();
            if (ready && !className.IsEmpty()) {
                char text[256];
                FixedStringBuilder builder{Span<char>(text)};
                ready = builder.TryAppend(R"({ "WorldClasses": { "worldSettingsClass": ")") &&
                        builder.TryAppend(className) && builder.TryAppend(R"(" } })") &&
                        settings.Context()
                            .AddLayerText(config::ConfigLayer::Project, "test", "Engine", "<test>",
                                          StringView(text, builder.ByteCount()))
                            .IsOk();
            }

            ready = ready && settings.Context().Sync().IsOk();
        }

        config.modules = &test::ProcessModules();
        config.settings = &settings.Context();
        config.fixedFrameDeltaSeconds = 1.0 / 60.0;
        config.registerModuleTypes = &RegisterSettingsFixtures;
    }

    test::config::ConfigFixture settings;
    EngineConfig config;
    bool ready = true;
};

} // namespace

// 절이 없거나 값이 비면 WorldSettings, 타입 도구 이름을 주면 그 클래스다. CreateWorld의 persistent
// Level이 그 클래스로 만들어지고, WorldCreateDesc::worldSettingsType이 덮는다.
TEST(WorldSettings_EngineResolvesProjectClass) {
    for (const bool section : {false, true}) {
        ClassHost host({}, section);
        REQUIRE(host.ready);
        SystemAllocator allocator;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(host.config));
        CHECK(engine.WorldSettingsClass() == ObjectTypeIdOf<WorldSettings>());
        REQUIRE(engine.Shutdown());
    }

    ClassHost host("ArenaWorldSettings");
    REQUIRE(host.ready);
    SystemAllocator allocator;
    Engine engine(allocator);
    REQUIRE(engine.Initialize(host.config));
    CHECK(engine.WorldSettingsClass() == ObjectTypeIdOf<world_fixture::ArenaWorldSettings>());
    auto world = engine.CreateWorld({});
    REQUIRE(world);
    auto rounds = world.Value()->WithWorldSettings<world_fixture::ArenaWorldSettings>(
        [](world_fixture::ArenaWorldSettings& value) noexcept { return value.rounds; });
    CHECK(rounds && rounds.Value() == 3);
    WorldCreateDesc desc;
    desc.name = "Night";
    desc.worldSettingsType = ObjectTypeIdOf<world_fixture::ArenaNightWorldSettings>();
    auto night = engine.CreateWorld(desc);
    REQUIRE(night);
    CHECK(night.Value()
              ->WithWorldSettings<world_fixture::ArenaNightWorldSettings>(
                  [](world_fixture::ArenaNightWorldSettings&) noexcept {})
              .IsOk());
    REQUIRE(engine.Shutdown());
}

// 파생 아님·추상·클래스 아님·도구 이름 형식 아님(C++ 이름) InvalidArgument, 없는 이름 NotFound —
// 시작이 실패한다.
TEST(WorldSettings_EngineRejectsInvalidProjectClass) {
    struct Case {
        StringView name;
        ErrorCode error;
    };
    const Case cases[] = {
        {"Actor", ErrorCode::InvalidArgument},
        {"AbstractWorldSettings", ErrorCode::InvalidArgument},
        {"WorldClassesSettings", ErrorCode::InvalidArgument},
        {"rocks::world_fixture::ArenaWorldSettings", ErrorCode::InvalidArgument},
        {"NoSuchWorldSettings", ErrorCode::NotFound},
    };
    for (const Case& entry : cases) {
        ClassHost host(entry.name);
        REQUIRE(host.ready);
        SystemAllocator allocator;
        Engine engine(allocator);
        auto initialized = engine.Initialize(host.config);
        CHECK(!initialized);
        if (!initialized) {
            CHECK(initialized.Error() == entry.error);
        }
    }
}

} // namespace engine_world_settings_tests_file
