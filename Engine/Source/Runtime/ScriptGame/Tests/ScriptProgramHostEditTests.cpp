#include "../../ScriptAssets/Tests/ScriptAssetTestScene.h"

#include <AssetTestFixtures/ScriptSoftAssets.generated.h>
#include <AssetTestFixtures/ScriptSoftAssets.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Subsystem.h>
#include <World/World.h>

// ScriptProgramHost 편집 bridge 묶음 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.111절 —
// EI6f3a3d): 레벨 편집기 소유자가 줄 `{셸 AssetManager, 셸 액션 사전, windowActions 거짓}`으로 입력
// 액션·에셋 리터럴 모듈이 첫 묶기(편집 World Initialize)에서 링크되고 편집 World에 등록된다.
// 사전이나 AssetManager가 없으면 편집 World는 묶이지 않은 채 열리고(f3-D11) 그 사유가 로그에 있다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_program_host_edit_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 장면의 ScriptPack 패키지 id다(`/Game/P1` — asset_test::FixedId 하위 값).
constexpr uint64 PackPackage = 1;
// 편집 World 문맥의 상위 값이다.
constexpr uint64 EditContextHigh = 0x45445442ull;
// 합류 host 시험의 임시 Registry 문맥 상위 값이다.
constexpr uint64 JoinContextHigh = 0x4a4f494eull;

constexpr StringView ActionSource = R"({ actions: [
  { name: "Jump", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
  { name: "Fire", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5a" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "ScriptPack", "id": @{ScriptPack}, "kind": "asset" }
] })";

// Signal은 입력 액션 리터럴과 에셋 Soft 리터럴을 필드 초기값으로 쓴다(둘 다 첫 묶기에서 링크된다).
constexpr StringView Program = R"(class Signal : Actor {
    var Jump: InputAction = Action("Jump");
    var Pack: Soft<ScriptPack>? = Asset("/Game/P1");
    var Count: int = 3;
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Signal", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Signal.Jump", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Signal.Pack", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Signal.Count", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false }
] })json";

constexpr TypeId SignalType{0, 0xf01};
constexpr Guid JumpId{0, 0xf11};
constexpr Guid PackId{0, 0xf12};
constexpr Guid CountId{0, 0xf13};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 어떤 bridge를 줄지다.
enum class Supply : uint8 {
    Both,
    NoActions,
    NoAssets,
};

// 에셋 장면·액션 사전·목록 폴더·host와 편집 World 한 벌이다. 소멸은 World Shutdown → EndWorld →
// World 소멸 → host Close → 장면 순이다.
struct Fixture {
    explicit Fixture(const char* tag, Supply supply) noexcept
        : scene(env), schema(env.allocator), compiled(env.allocator), actions(env.allocator),
          folder("script-host-edit", tag) {
        prepared = Prepare() && OpenHost(supply);
    }

    ~Fixture() {
        End();
        if (host) {
            CHECK(host->Close().IsOk());
        }
    }

    // 장면·사전·목록을 만든다(host와 무관 — 다시 세우기가 그대로 쓴다).
    bool Prepare() noexcept {
        if (!env.Ready() || !RegisterScriptWorldTypes(env.modules)) {
            return FailWith("register", "asset and ScriptWorld types");
        }

        if (!scene.AddAsset<asset_fixture::ScriptPack>(PackPackage) || !scene.Start()) {
            return FailWith("scene", "cooked packages");
        }

        input::ActionNameDictionaryBuilder builder(env.allocator);
        StringBuilder<256> report(env.allocator);
        if (!builder.TryAddText(ActionSource, "Actions.json5") ||
            !builder.TryBuild(actions, report)) {
            return FailWith("actions", report.View());
        }

        if (!ExpandSchema(env.types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule* const modules[] = {module};
        if (!folder.made || !folder.WriteProgram(modules, {})) {
            return FailWith("folder", folder.listPath.View());
        }

        return true;
    }

    // 새 host를 supply의 bridge 묶음으로 연다(레벨 편집기 공급 모양 — 창 사전 방식은 쓰지 않는다).
    bool OpenHost(Supply supply) noexcept {
        auto made = UniquePtr<ScriptProgramHost>::TryMake(env.allocator, env.allocator);
        if (!made) {
            return FailWith("host", "allocation");
        }

        host = Move(made.Value());
        ScriptProgramBridges bridges;
        bridges.assets = supply == Supply::NoAssets ? nullptr : scene.manager.Get();
        bridges.actions = supply == Supply::NoActions ? nullptr : &actions;
        bridges.windowActions = false;
        auto opened = host->Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail);
        return opened ? true : FailWith("open", ErrorCodeName(opened.Error()));
    }

    // 프로그램을 처음부터 다시 세운다(f3-D9 — World를 끝내고 host를 닫은 뒤 새 host).
    bool Rebuild(Supply supply) noexcept {
        End();
        if (!host->Close()) {
            return FailWith("host", "close");
        }

        host.Reset();
        return OpenHost(supply);
    }

    // 레벨 편집 World를 만들고 연다(바깥 창이 host의 session을 준다 — f3-D2).
    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "Level";
        desc.context = {EditContextHigh, 1};
        desc.kind = WorldKind::Editor;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &host->Session()};
        auto created = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return world->Initialize() ? true : FailWith("world", "Initialize");
    }

    // 레벨 세션의 World 끝 hook과 같다(묶였으면 푼다).
    void End() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (host && host->Session().BoundWorld() == world.Get()) {
            CHECK(host->Session().EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    bool Read(ObjectHandle object, Guid field, FieldValue& value) noexcept {
        const PathStep step{field};
        return PathRead(world->Objects(), world->Access(), object,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    asset_test::AssetEnv env;
    test::script_assets::AssetScene scene;
    StringBuilder<1024> schema;
    Compiled compiled;
    input::ActionNameDictionary actions;
    test::script_game::ProgramFolderFiles folder;
    UniquePtr<ScriptProgramHost> host;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// 두 bridge를 다 준 host: 편집 World가 묶이고 Signal이 등록된다. 편집 World에서 만든 Signal의 액션
// 리터럴 필드는 사전의 Jump 실효 id(Fire가 아니다), Soft 리터럴 필드는 P1 패키지 id이고 일반 필드는
// 초기값이다. Warning·Error가 없다.
TEST(ScriptProgramHost_EditBridgesLinkLiterals) {
    Logs logs;
    Fixture fixture("link", Supply::Both);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    CHECK(fixture.host->Session().BoundWorld() == fixture.world.Get());
    auto signal = fixture.world->SpawnActor(SignalType);
    REQUIRE(signal);
    FieldValue jump(fixture.env.allocator);
    REQUIRE(fixture.Read(signal.Value(), JumpId, jump));
    CHECK(jump.kind == ValueKind::Guid);
    CHECK(jump.guid == fixture.actions.IdOf(fixture.actions.Find("Jump")));
    CHECK(jump.guid != fixture.actions.IdOf(fixture.actions.Find("Fire")));
    FieldValue pack(fixture.env.allocator);
    REQUIRE(fixture.Read(signal.Value(), PackId, pack));
    CHECK(pack.kind == ValueKind::SoftObjectReference);
    CHECK(pack.guid == asset_test::FixedId(PackPackage).value);
    FieldValue count(fixture.env.allocator);
    REQUIRE(fixture.Read(signal.Value(), CountId, count));
    CHECK(count.signedInteger == 3);
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(logs.Warnings() == 0);
    REQUIRE(fixture.world->DestroyActor(signal.Value()));
    REQUIRE(fixture.world->Tick(Frame));
}

// bridge 하나가 빠진 host: 링크 거부는 첫 묶기의 일이라(f3d-D1) 편집 World는 묶이지 않은 채 열리고
// (f3-D11) 사유가 로그에 있으며 Signal을 만들 수 없다. host는 열린 채다. 빠진 bridge를 주고 다시
// 세우면(f3-D9) 다음 편집 World가 묶인다.
TEST(ScriptProgramHost_EditBridgesMissingRefuseLink) {
    struct Case {
        const char* tag;
        Supply supply;
        StringView reason;
    };
    const Case cases[] = {
        {"no-actions", Supply::NoActions,
         "no action name dictionary is given to the script input bridge"},
        {"no-assets", Supply::NoAssets, "no asset manager is given to the script asset bridge"},
    };
    for (const Case& refused : cases) {
        Logs logs;
        Fixture fixture(refused.tag, refused.supply);
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Open());
        CHECK(fixture.host->IsOpen());
        CHECK(fixture.host->Session().BoundWorld() == nullptr);
        CHECK(logs.Contains("opens without Sparks scripts"));
        CHECK(logs.Contains(refused.reason));
        // f3-D11의 Error 한 줄(사유를 담는다)뿐이고, 형이 없는 만들기는 NotFound이며 Error를 더하지
        // 않는다.
        CHECK(logs.Errors() == 1);
        auto refusedSpawn = fixture.world->SpawnActor(SignalType);
        REQUIRE(!refusedSpawn);
        CHECK(refusedSpawn.Error() == ErrorCode::NotFound);
        CHECK(logs.Errors() == 1);

        REQUIRE(fixture.Rebuild(Supply::Both));
        REQUIRE(fixture.Open());
        CHECK(fixture.host->Session().BoundWorld() == fixture.world.Get());
        CHECK(fixture.world->SpawnActor(SignalType));
        CHECK(logs.Errors() == 1);
    }
}

// 합류 host(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D2·R4): parent 세대와 bridge
// 설정을 빌려 열고 자기 bridge 넷으로 임시 Registry에 링크한다(액션·에셋 리터럴 모두). parent가
// 묶이지 않았으면 합류 session이 클래스를 직접 등록하고 풀면 해제한다. 합류가 열린 동안 parent
// Close는 Busy이고, 합류 host의 reload·두 번째 열기와 열리지 않은 parent는 거부한다.
TEST(ScriptProgramHost_OpenJoined) {
    Logs logs;
    Fixture fixture("joined", Supply::Both);
    REQUIRE(fixture.prepared);
    ScriptProgramHost& parent = *fixture.host;
    {
        ScriptProgramHost unopened(fixture.env.allocator);
        ScriptProgramHost orphan(fixture.env.allocator);
        CHECK(orphan.OpenJoined(unopened).Error() == ErrorCode::WrongContext);
        CHECK(orphan.Close().IsOk());
    }

    ScriptProgramHost joined(fixture.env.allocator, parent.Session().TypeShare());
    REQUIRE(joined.OpenJoined(parent));
    CHECK(joined.IsOpen());
    CHECK(joined.CurrentProgram() == parent.CurrentProgram());
    CHECK(joined.Bridges().actions == &fixture.actions);
    CHECK(joined.Bridges().assets == parent.Bridges().assets);
    CHECK(parent.JoinedCount() == 1);
    CHECK(joined.OpenJoined(parent).Error() == ErrorCode::WrongContext);
    CHECK(joined.ReloadProgram().Error() == ErrorCode::WrongContext);
    CHECK(parent.Close().Error() == ErrorCode::Busy);
    CHECK(parent.IsOpen());
    CHECK(logs.Contains("joined hosts still borrow its program"));

    const uint32 before = fixture.env.types.Stats().registeredTypes;
    {
        ObjectRegistry registry(fixture.env.allocator, fixture.env.types, {JoinContextHigh, 1});
        StringBuilder<256> reason(fixture.env.allocator);
        REQUIRE(joined.Session().BindRegistry(registry, registry.OwnerAccess(),
                                              ScriptRegistryContext{}, reason));
        CHECK(fixture.env.types.Stats().registeredTypes == before + 1);
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        REQUIRE(joined.Session().ReleaseRegistry(registry));
    }

    CHECK(fixture.env.types.Stats().registeredTypes == before);
    REQUIRE(joined.Close());
    CHECK(parent.JoinedCount() == 0);
    CHECK(!joined.IsOpen());
}

// parent가 편집 World에 묶여 있으면 합류 host는 parent의 공유 객체에 합류해 다시 등록하지 않는다.
TEST(ScriptProgramHost_JoinedSharesBoundParent) {
    Logs logs;
    Fixture fixture("joined-bound", Supply::Both);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    ScriptProgramHost& parent = *fixture.host;
    REQUIRE(parent.Session().BoundWorld() == fixture.world.Get());
    ScriptTypeShare* share = parent.Session().TypeShare();
    REQUIRE(share != nullptr);
    ScriptProgramHost joined(fixture.env.allocator, share);
    REQUIRE(joined.OpenJoined(parent));
    const uint32 before = fixture.env.types.Stats().registeredTypes;
    {
        ObjectRegistry registry(fixture.env.allocator, fixture.env.types, {JoinContextHigh, 2});
        StringBuilder<256> reason(fixture.env.allocator);
        REQUIRE(joined.Session().BindRegistry(registry, registry.OwnerAccess(),
                                              ScriptRegistryContext{}, reason));
        CHECK(share->RuntimeCount() == 2);
        CHECK(fixture.env.types.Stats().registeredTypes == before);
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        REQUIRE(joined.Session().ReleaseRegistry(registry));
    }

    CHECK(share->RuntimeCount() == 1);
    CHECK(fixture.env.types.Stats().registeredTypes == before);
    REQUIRE(joined.Close());
    CHECK(logs.Warnings() == 0);
}

} // namespace script_program_host_edit_tests_file
