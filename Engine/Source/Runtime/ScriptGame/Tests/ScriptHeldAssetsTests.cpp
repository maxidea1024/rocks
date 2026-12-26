#include "../../ScriptAssets/Tests/ScriptAssetTestScene.h"
#include "../Private/ScriptDirectorAssets.h"
#include "../Private/ScriptHeldAssets.h"

#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <ScriptGame/ScriptProgram.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Subsystem.h>
#include <World/World.h>

// 어느 패키지의 의존도 아닌 Sparks 클래스의 에셋 상주 시험이다(Docs/Design/SparksRelease.ko.md
// 4.1.1절): WorldService의 하드 리터럴은 늘 쥐고, 준 클래스의 것은 줄 때만 쥔다. 쥐면 World가
// service를 만들며 그 에셋을 쓸 수 있다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_held_assets_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// service, 클래스, 아무도 부르지 않는 함수가 쓰는 에셋이다.
constexpr uint64 ServicePack = 1;
constexpr uint64 ClassPack = 2;
constexpr uint64 UnusedPack = 3;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

constexpr StringView Program = R"(open class Shelf : WorldService {
    var Kit: ScriptPack = Asset("/Game/P1");
}

class Store : Shelf {
}

class Signal : Actor {
    fn Pick(): ScriptPack {
        return Asset("/Game/P2");
    }
}

class Plain : Actor {
}

fn Spare(): ScriptPack {
    return Asset("/Game/P3");
}
)";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Store"] })";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Shelf", "id": "00000000000000000000000000002e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Store", "id": "00000000000000000000000000002e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Signal", "id": "00000000000000000000000000002e03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Plain", "id": "00000000000000000000000000002e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Shelf.Kit", "id": "00000000000000000000000000002e11", "aliases": [], "retired": false }
] })json";

constexpr TypeId SignalType{0, 0x2e03};
constexpr Guid KitId{0, 0x2e11};
// 에셋을 쓰지 않는 클래스다.
constexpr TypeId PlainType{0, 0x2e04};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 에셋 장면과 프로그램이다.
struct Fixture {
    explicit Fixture(const char* tag) noexcept
        : scene(env), schema(env.allocator), compiled(env.allocator), folder("script-held", tag),
          held(env.allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        held.Release();
        if (host.IsOpen()) {
            CHECK(host.Close().IsOk());
        }
    }

    bool Prepare() noexcept {
        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules)) {
            return FailWith("register", "asset and ScriptWorld types");
        }

        using asset_fixture::ScriptPack;
        if (!scene.AddAsset<ScriptPack>(ServicePack) || !scene.AddAsset<ScriptPack>(ClassPack) ||
            !scene.AddAsset<ScriptPack>(UnusedPack) || !scene.Start()) {
            return FailWith("scene", "cooked packages");
        }

        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* const modules[] = {module};
        if (!folder.made || !folder.WriteProgram(modules, {})) {
            return FailWith("folder", folder.listPath.View());
        }

        ScriptProgramBridges bridges;
        bridges.assets = scene.manager.Get();
        bridges.windowActions = false;
        auto opened = host.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail);
        return opened ? true : FailWith("open", ErrorCodeName(opened.Error()));
    }

    Result<void> Hold(Span<const TypeId> classes) noexcept {
        return held.Hold(*scene.manager, *host.CurrentProgram(), classes);
    }

    // service의 `Kit`에 그 에셋을 다시 쓴다. 상주하지 않으면 거짓이다.
    bool UsesKit(World& world) noexcept {
        auto& scripts = *world.GetSubsystem<ScriptWorldSubsystem>();
        if (scripts.ServiceCount() != 1) {
            return FailWith("service", "Main.Store was not made");
        }

        FieldValue value(env.allocator);
        value.kind = ValueKind::SoftObjectReference;
        value.guid = asset_test::FixedId(ServicePack).value;
        const PathStep step{KitId};
        return PathWrite(world.Objects(), world.Access(), scripts.Service(0),
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    asset_test::AssetEnv env;
    test::script_assets::AssetScene scene;
    StringBuilder<1024> schema;
    Compiled compiled;
    test::script_game::ProgramFolderFiles folder;
    ScriptProgramHost host{env.allocator};
    ScriptHeldAssets held;
    bool prepared = false;
};

} // namespace

// service(기반 클래스의 초기값 포함)의 것은 늘, 클래스의 것은 목록에 있을 때만 쥔다. 다시 쥐면
// 바꾸고, 놓으면 상주를 붙잡지 않는다.
TEST(ScriptHeldAssets_ServicesAndClasses) {
    Logs logs;
    Fixture fixture("classes");
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Hold({}));
    CHECK(fixture.held.Count() == 1);
    CHECK(fixture.scene.Leases(ServicePack) == 1);
    CHECK(fixture.scene.Leases(ClassPack) == 0);

    // 엔진 클래스와 모르는 클래스는 건너뛴다. 겹친 클래스는 한 번만 쥔다.
    const TypeId classes[] = {SignalType, TypeIdOf<Actor>(), SignalType, TypeId{0, 0x2eff}};
    REQUIRE(fixture.Hold(classes));
    REQUIRE(fixture.scene.manager->Pump());
    CHECK(fixture.held.Count() == 2);
    CHECK(fixture.scene.Leases(ServicePack) == 1);
    CHECK(fixture.scene.Leases(ClassPack) == 1);
    CHECK(fixture.scene.Leases(UnusedPack) == 0);

    fixture.held.Release();
    REQUIRE(fixture.scene.manager->Pump());
    CHECK(fixture.held.Count() == 0);
    CHECK(fixture.scene.Leases(ServicePack) == 0);
    CHECK(logs.Errors() == 0);
}

// 쥐고 연 World의 service는 그 에셋을 쓴다. 쥐지 않으면 값은 있어도 상주하지 않아 쓸 수 없다(엔진
// 쓰기가 상주를 요구하는 것으로 본다).
TEST(ScriptHeldAssets_ServiceUsesItsAsset) {
    for (const bool hold : {false, true}) {
        Logs logs;
        Fixture fixture(hold ? "world" : "world-bare");
        REQUIRE(fixture.prepared);
        if (hold) {
            REQUIRE(fixture.Hold({}));
        }

        WorldDesc desc;
        desc.name = "Held";
        desc.context = {0x48454c44ull, 1};
        desc.kind = WorldKind::Game;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &fixture.host.Session()};
        auto world = UniquePtr<World>::TryMake(fixture.env.allocator, fixture.env.allocator,
                                               fixture.env.types, desc);
        REQUIRE(world);
        REQUIRE(world.Value()->Initialize());
        CHECK(fixture.UsesKit(*world.Value()) == hold);
        CHECK(logs.Contains("the asset is not resident") == !hold);
        // 거부는 받지 않은 자리도 오류로 알린다.
        CHECK(logs.Contains("was not taken by host value kind") == !hold);
        CHECK((logs.Errors() == 0) == hold);
        CHECK(world.Value()->Shutdown().IsOk());

        if (fixture.host.Session().BoundWorld() == world.Value().Get()) {
            CHECK(fixture.host.Session().EndWorld(*world.Value(), ScriptWorldEnd::Travel).IsOk());
        }

        world.Value().Reset();
    }
}

// 올리지 못한 에셋은 로그로 남기고 나머지를 쥐며, 그 오류를 돌려준다.
TEST(ScriptHeldAssets_FailedLoadKeepsTheRest) {
    Logs logs;
    Fixture fixture("failed");
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.scene.io.files.Size() == 3);
    fixture.scene.io.files[ClassPack - 1].completeError = ErrorCode::DependencyFailed;
    const TypeId classes[] = {SignalType};
    CHECK(!fixture.Hold(classes));
    CHECK(fixture.held.Count() == 1);
    CHECK(fixture.scene.Leases(ServicePack) == 1);

    // Director는 따로 쥐므로, 레벨 클래스의 에셋이 빠져도 자기 에셋이 있으면 성공이다. 자기 것이
    // 빠지면 실패하고, 다음에 다시 올린다.
    ScriptDirectorAssets director(fixture.env.allocator);
    const ScriptProgram& program = *fixture.host.CurrentProgram();
    AssetManager& assets = *fixture.scene.manager;
    CHECK(director.Choose(assets, program, PlainType).IsOk());
    CHECK(director.Holds(program, PlainType) && director.Count() == 0);
    CHECK(!director.Choose(assets, program, SignalType).IsOk());
    CHECK(!director.Holds(program, SignalType) && !director.NeedsRefresh(program));
    CHECK(logs.Contains("is used by a Sparks WorldService, the GameDirector or a class of the "
                        "level and could not be loaded"));
}

// Director의 에셋은 service의 것과 따로 쥔다: 바꾸면 앞의 것을 놓고, 놓으면 잊는다. 다른
// 프로그램(reload)이면 다시 구한다.
TEST(ScriptDirectorAssets_ChoosesAndReleases) {
    Logs logs;
    Fixture fixture("director");
    REQUIRE(fixture.prepared);
    const ScriptProgram& program = *fixture.host.CurrentProgram();
    AssetManager& assets = *fixture.scene.manager;
    ScriptDirectorAssets director(fixture.env.allocator);
    CHECK(!director.NeedsRefresh(program));
    REQUIRE(director.Refresh(assets, program));
    CHECK(director.Count() == 0);

    REQUIRE(director.Choose(assets, program, SignalType));
    CHECK(director.Holds(program, SignalType) && director.Count() == 1);
    CHECK(fixture.scene.Leases(ClassPack) == 1 && fixture.scene.Leases(ServicePack) == 0);

    SystemAllocator other;
    ScriptProgramHost second{other};
    ScriptProgramBridges bridges;
    bridges.assets = &assets;
    bridges.windowActions = false;
    REQUIRE(second.Open(fixture.folder.listPath.View(), bridges, ScriptProgramMissing::Fail));
    CHECK(director.NeedsRefresh(*second.CurrentProgram()));
    REQUIRE(director.Refresh(assets, *second.CurrentProgram()));
    CHECK(director.Holds(*second.CurrentProgram(), SignalType) &&
          !director.Holds(program, SignalType) && director.Count() == 1);

    REQUIRE(director.Choose(assets, program, PlainType));
    REQUIRE(assets.Pump());
    CHECK(director.Count() == 0 && fixture.scene.Leases(ClassPack) == 0);

    REQUIRE(director.Choose(assets, program, SignalType));
    director.Release();
    REQUIRE(assets.Pump());
    CHECK(!director.Holds(program, SignalType) && !director.NeedsRefresh(program));
    CHECK(fixture.scene.Leases(ClassPack) == 0);
    CHECK(second.Close().IsOk());
    CHECK(logs.Errors() == 0);
}

} // namespace script_held_assets_tests_file
