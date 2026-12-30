#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// 공유 등록 시험이다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.3절 g2). 한 TypeRegistry 위의 두
// World에 각자 session을 두고 공유 객체(ScriptTypeShare)로 등록을 함께 쓴다. 함수표는 객체의
// Registry를 묶은 runtime으로 dispatch한다: 각 World의 hook·필드 읽기·쓰기가 자기 runtime에서
// 돌고, 그 World의 session이 클래스를 갖지 않으면 attach가 WrongContext다(g2a). 같은 모듈은 두
// 번째 runtime이 합류하고, 등록 runtime이 먼저 떠나면 기록을 공유 객체로 넘기며, 마지막 runtime이
// 떠날 때 타입이 풀린다(g2b).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_share_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Trace는 hook 순서의 십진 기록이다: Awake 1, Enable 2, Tick 3.
constexpr StringView Program = R"(class Walker : Actor {
    var Trace: int = 0;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Tick() {
        Trace = Trace * 10 + 3;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Trace", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false }
] })json";

constexpr StringView ExtraProgram = R"(class Hopper : Actor {
    var Trace: int = 0;

    on Awake() {
        Trace = Trace * 10 + 7;
    }
}
)";

constexpr StringView ExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Hopper", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Hopper.Trace", "id": "00000000000000000000000000000b21", "aliases": [], "retired": false }
] })json";

// 같은 경로·같은 manifest의 다른 빌드다(Trace 기본값이 다르다 — 등록 서명이 다르다, 28장 32.4절
// a-D3. 본문만 다른 빌드는 합류한다).
constexpr StringView OtherProgram = R"(class Walker : Actor {
    var Trace: int = 9;

    on Awake() {
        Trace = Trace * 10 + 1;
    }

    on Enable() {
        Trace = Trace * 10 + 2;
    }

    on Tick() {
        Trace = Trace * 10 + 4;
    }
}
)";

constexpr TypeId WalkerType{0, 0xb01};
constexpr Guid WalkerTraceId{0, 0xb11};
constexpr TypeId HopperType{0, 0xb02};
constexpr Guid HopperTraceId{0, 0xb21};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// World 하나와 그 session이다.
struct Place {
    explicit Place(Allocator& allocator, ScriptTypeShare* share) noexcept
        : session(allocator, share) {
    }

    ScriptSession session;
    UniquePtr<World> world;
};

// 두 번째 자리 session의 모듈이다: Extra(다른 모듈), Same(Main과 같은 모듈 — 합류), Other(Main과
// 같은 경로의 다른 빌드).
enum class SideModule : uint8 {
    Extra,
    Same,
    Other
};

// 타입·공유 객체·컴파일과 두 자리(Main 모듈 session·side 모듈 session)다. 소멸은 World Shutdown →
// EndWorld → World 소멸 → session Close → 공유 객체 → 타입 순이다.
struct Fixture {
    explicit Fixture(SideModule sideModule = SideModule::Extra) noexcept
        : types(allocator), modules(types, allocator), share(allocator, types), schema(allocator),
          compiled(allocator), extraCompiled(allocator), otherCompiled(allocator),
          main(allocator, &share), side(allocator, &share), reason(allocator) {
        prepared = Prepare(sideModule);
    }

    ~Fixture() {
        End(main);
        End(side);
        CHECK(share.RuntimeCount() == 0);
        CHECK(share.ClassCount() == 0);
        CHECK(share.ModuleCount() == 0);
        CHECK(modules.Unregister().IsOk());
    }

    void End(Place& place) noexcept {
        if (place.world) {
            CHECK(place.world->Shutdown().IsOk());
            if (place.session.BoundWorld() == place.world.Get()) {
                CHECK(place.session.EndWorld(*place.world).IsOk());
            }

            place.world.Reset();
        }

        CHECK(place.session.Close().IsOk());
    }

    bool Prepare(SideModule sideModule) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        extra = extraCompiled.Build(schema.View(), ExtraProgram, "Extra.spark", ExtraManifest);
        other = otherCompiled.Build(schema.View(), OtherProgram, "Main.spark", Manifest);
        if (module == nullptr || extra == nullptr || other == nullptr) {
            return FailWith("compile", module == nullptr  ? compiled.FirstDiagnostic()
                                       : extra == nullptr ? extraCompiled.FirstDiagnostic()
                                                          : otherCompiled.FirstDiagnostic());
        }

        const sparks::BytecodeModule& sideBytecode = sideModule == SideModule::Extra  ? *extra
                                                     : sideModule == SideModule::Same ? *module
                                                                                      : *other;
        if (!main.session.AddModule(*module, reason) ||
            !side.session.AddModule(sideBytecode, reason)) {
            return FailWith("module", reason.View());
        }

        return true;
    }

    // place의 session을 쓰는 World를 만들어 시작한다.
    bool Open(Place& place, uint64 context) noexcept {
        if (!Create(place, context)) {
            return false;
        }

        if (!place.world->Initialize() || !place.world->BeginPlay()) {
            return FailWith("world", "start");
        }

        return true;
    }

    // place의 session을 쓰는 World를 만든다(시작하지 않는다).
    bool Create(Place& place, uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Share";
        desc.context = {0x53484152ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &place.session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        place.world = Move(created.Value());
        return true;
    }

    bool IntIs(World& world, ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world.Objects(), world.Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(value.signedInteger));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    Result<void> WriteInt(World& world, ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return PathWrite(world.Objects(), world.Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    ScriptTypeShare share;
    StringBuilder<1024> schema;
    Compiled compiled;
    Compiled extraCompiled;
    Compiled otherCompiled;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::BytecodeModule* extra = nullptr;
    const sparks::BytecodeModule* other = nullptr;
    Place main;
    Place side;
    StringBuilder<256> reason;
    bool prepared = false;
};

} // namespace

// 함수표는 객체의 Registry를 묶은 runtime으로 간다: 두 World의 hook·필드 읽기·엔진 쓰기가 각자
// runtime에서 돌고, World의 session이 갖지 않은 클래스 객체는 attach가 WrongContext(원인 로그)라
// 만들어지지 않는다.
TEST(ScriptWorld_ShareDispatchByRegistry) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Open(fixture.side, 2));
    CHECK(fixture.share.RuntimeCount() == 2);
    CHECK(fixture.share.ClassCount() == 2);
    World& mainWorld = *fixture.main.world;
    World& sideWorld = *fixture.side.world;
    CHECK(fixture.share.RuntimeFor(&mainWorld.Objects()) == fixture.main.session.Runtime());
    CHECK(fixture.share.RuntimeFor(&sideWorld.Objects()) == fixture.side.session.Runtime());
    CHECK(fixture.share.RuntimeForDomain(sideWorld.Objects().HandleDomain()) ==
          fixture.side.session.Runtime());

    auto walker = mainWorld.SpawnActor(WalkerType);
    REQUIRE(walker);
    auto hopper = sideWorld.SpawnActor(HopperType);
    REQUIRE(hopper);
    CHECK(fixture.IntIs(mainWorld, walker.Value(), WalkerTraceId, 12));
    CHECK(fixture.IntIs(sideWorld, hopper.Value(), HopperTraceId, 7));
    REQUIRE(mainWorld.Tick(Frame));
    REQUIRE(sideWorld.Tick(Frame));
    CHECK(fixture.IntIs(mainWorld, walker.Value(), WalkerTraceId, 123));
    CHECK(fixture.IntIs(sideWorld, hopper.Value(), HopperTraceId, 7));
    CHECK(fixture.main.session.Runtime()->Session().AttachedCount() == 1);
    CHECK(fixture.side.session.Runtime()->Session().AttachedCount() == 1);

    // 엔진 쓰기(prepare·commit)도 그 객체의 runtime에 닿는다.
    REQUIRE(fixture.WriteInt(sideWorld, hopper.Value(), HopperTraceId, 40));
    CHECK(fixture.IntIs(sideWorld, hopper.Value(), HopperTraceId, 40));
    REQUIRE(fixture.WriteInt(mainWorld, walker.Value(), WalkerTraceId, 5));
    REQUIRE(mainWorld.Tick(Frame));
    CHECK(fixture.IntIs(mainWorld, walker.Value(), WalkerTraceId, 53));

    // World의 session이 갖지 않은 클래스는 그 World에 만들어지지 않는다.
    CHECK(!mainWorld.SpawnActor(HopperType));
    CHECK(!sideWorld.SpawnActor(WalkerType));
    CHECK(logs.Contains("can only be made in the World its script session is bound to"));
    CHECK(fixture.main.session.Runtime()->Session().AttachedCount() == 1);
    CHECK(fixture.side.session.Runtime()->Session().AttachedCount() == 1);
}

// 묶기 규칙: Registry 하나에 runtime 하나(session 묶기와 runtime 다시 묶기 모두 거부), 다른
// TypeRegistry의 공유 객체 거부. session이 끝나면 자리·공유 클래스가 풀리고 새 session이 그 자리를
// 다시 쓴다.
TEST(ScriptWorld_ShareBindRules) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open(fixture.main, 1));
    World& mainWorld = *fixture.main.world;

    // 이미 다른 session이 묶인 Registry에 session을 묶지 않는다.
    {
        ScriptSession other(fixture.allocator, &fixture.share);
        CHECK(other.BindWorld(mainWorld, fixture.reason).Error() == ErrorCode::InvalidArgument);
        CHECK(other.Runtime() == nullptr);
    }

    CHECK(logs.Contains("another script session is bound to the World's registry"));

    // 묶이지 않은 runtime도 그 Registry에 다시 묶이지 않는다.
    {
        ObjectRegistry scratch(fixture.allocator, fixture.types, {0x53435243ull, 1});
        ScriptRuntime runtime(fixture.allocator, scratch, scratch.OwnerAccess(), &fixture.share);
        CHECK(fixture.share.RuntimeCount() == 2);
        CHECK(fixture.share.RuntimeFor(&scratch) == &runtime);
        REQUIRE(runtime.ReleaseWorld());
        CHECK(fixture.share.RuntimeFor(&scratch) == nullptr);
        CHECK(runtime.BindRegistry(mainWorld.Objects(), mainWorld.Access()).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(runtime.BindRegistry(scratch, scratch.OwnerAccess()));
        CHECK(fixture.share.RuntimeFor(&scratch) == &runtime);
        REQUIRE(runtime.CloseSession());
    }

    CHECK(logs.Contains("another Sparks runtime is bound to the registry"));
    CHECK(fixture.share.RuntimeCount() == 1);

    // 다른 TypeRegistry의 공유 객체로는 묶지 않는다.
    {
        TypeRegistry otherTypes(fixture.allocator);
        ScriptTypeShare foreign(fixture.allocator, otherTypes);
        ScriptSession other(fixture.allocator, &foreign);
        CHECK(other.BindWorld(mainWorld, fixture.reason).Error() == ErrorCode::InvalidArgument);
        CHECK(foreign.RuntimeCount() == 0);
    }

    CHECK(logs.Contains("another type registry than the shared one"));

    // session이 끝나면 자리와 공유 클래스가 풀리고, 새 session이 다시 쓴다.
    REQUIRE(fixture.Open(fixture.side, 2));
    CHECK(fixture.share.RuntimeCount() == 2);
    CHECK(fixture.share.ClassCount() == 2);
    fixture.End(fixture.side);
    CHECK(fixture.share.RuntimeCount() == 1);
    CHECK(fixture.share.ClassCount() == 1);
    REQUIRE(fixture.Open(fixture.side, 3));
    CHECK(fixture.share.RuntimeCount() == 2);
    CHECK(fixture.share.ClassCount() == 2);
    auto hopper = fixture.side.world->SpawnActor(HopperType);
    REQUIRE(hopper);
    CHECK(fixture.IntIs(*fixture.side.world, hopper.Value(), HopperTraceId, 7));
}

// 같은 모듈은 두 번째 runtime이 합류한다(공유 클래스 하나, 제공 수 2): 두 World의 같은 클래스
// 객체가 따로 필드 값을 갖는다. 등록 runtime이 먼저 떠나면 기록을 공유 객체로 넘겨 남은 World가
// 계속 돌고, 새 runtime이 넘긴 등록에 다시 합류한다. 마지막 runtime이 떠나면(넘긴 기록의
// token으로) 타입이 풀린다.
TEST(ScriptWorld_ShareJoinsSameModule) {
    Logs logs;
    Fixture fixture(SideModule::Same);
    REQUIRE(fixture.prepared);
    const StringView path = fixture.module->String(fixture.module->path);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Open(fixture.side, 2));
    CHECK(fixture.share.RuntimeCount() == 2);
    CHECK(fixture.share.ClassCount() == 1);
    CHECK(fixture.share.ModuleCount() == 1);
    CHECK(fixture.share.ModuleProviders(path) == 2);
    CHECK(fixture.side.session.Runtime()->ClassCount() == 1);

    auto walker = fixture.main.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    auto sideWalker = fixture.side.world->SpawnActor(WalkerType);
    REQUIRE(sideWalker);
    REQUIRE(fixture.main.world->Tick(Frame));
    REQUIRE(fixture.main.world->Tick(Frame));
    REQUIRE(fixture.side.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.main.world, walker.Value(), WalkerTraceId, 1233));
    CHECK(fixture.IntIs(*fixture.side.world, sideWalker.Value(), WalkerTraceId, 123));
    REQUIRE(fixture.WriteInt(*fixture.side.world, sideWalker.Value(), WalkerTraceId, 9));
    CHECK(fixture.IntIs(*fixture.side.world, sideWalker.Value(), WalkerTraceId, 9));
    CHECK(fixture.IntIs(*fixture.main.world, walker.Value(), WalkerTraceId, 1233));

    // 등록 runtime(main)이 먼저 떠난다: 타입은 남고 side World가 계속 돈다.
    fixture.End(fixture.main);
    CHECK(fixture.share.RuntimeCount() == 1);
    CHECK(fixture.share.ClassCount() == 1);
    CHECK(fixture.share.ModuleProviders(path) == 1);
    CHECK(fixture.types.Acquire(WalkerType).IsOk());
    REQUIRE(fixture.side.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.side.world, sideWalker.Value(), WalkerTraceId, 93));
    auto later = fixture.side.world->SpawnActor(WalkerType);
    REQUIRE(later);
    CHECK(fixture.IntIs(*fixture.side.world, later.Value(), WalkerTraceId, 12));

    // 새 runtime이 넘긴 등록에 합류한다.
    REQUIRE(fixture.Open(fixture.main, 3));
    CHECK(fixture.share.ModuleProviders(path) == 2);
    auto again = fixture.main.world->SpawnActor(WalkerType);
    REQUIRE(again);
    REQUIRE(fixture.main.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.main.world, again.Value(), WalkerTraceId, 123));

    // 합류 runtime(side)이 떠나고, 마지막 runtime(main — 역시 합류)이 떠나면 넘긴 기록으로 풀린다.
    fixture.End(fixture.side);
    CHECK(fixture.share.ModuleProviders(path) == 1);
    CHECK(fixture.types.Acquire(WalkerType).IsOk());
    REQUIRE(fixture.main.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.main.world, again.Value(), WalkerTraceId, 1233));
    fixture.End(fixture.main);
    CHECK(fixture.share.RuntimeCount() == 0);
    CHECK(fixture.share.ClassCount() == 0);
    CHECK(fixture.share.ModuleCount() == 0);
    CHECK(fixture.types.Acquire(WalkerType).Error() == ErrorCode::NotFound);
    CHECK(logs.Warnings() == 0);
}

// 합류한 runtime이 먼저 떠나면 등록 runtime은 그대로 돌고, 그것이 떠날 때 자기 token으로 푼다.
TEST(ScriptWorld_ShareJoinerLeavesFirst) {
    Logs logs;
    Fixture fixture(SideModule::Same);
    REQUIRE(fixture.prepared);
    const StringView path = fixture.module->String(fixture.module->path);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Open(fixture.side, 2));
    auto walker = fixture.main.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    fixture.End(fixture.side);
    CHECK(fixture.share.ModuleProviders(path) == 1);
    CHECK(fixture.share.ClassCount() == 1);
    REQUIRE(fixture.main.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.main.world, walker.Value(), WalkerTraceId, 123));
    fixture.End(fixture.main);
    CHECK(fixture.share.ModuleCount() == 0);
    CHECK(fixture.types.Acquire(WalkerType).Error() == ErrorCode::NotFound);
    CHECK(logs.Warnings() == 0);
}

// 같은 경로의 다른 빌드(content hash가 다르다)는 합류하지 않는다: 그 World는 묶이지 않고(원인
// 로그) 먼저 넣은 runtime은 그대로다.
TEST(ScriptWorld_ShareRefusesOtherBuild) {
    Logs logs;
    Fixture fixture(SideModule::Other);
    REQUIRE(fixture.prepared);
    const StringView path = fixture.module->String(fixture.module->path);
    REQUIRE(fixture.Open(fixture.main, 1));
    REQUIRE(fixture.Create(fixture.side, 2));
    CHECK(!fixture.side.world->Initialize());
    CHECK(fixture.side.session.BoundWorld() == nullptr);
    CHECK(fixture.side.session.Runtime() == nullptr);
    CHECK(logs.Contains("loaded a build of it with other declarations or defaults"));
    CHECK(fixture.share.RuntimeCount() == 1);
    CHECK(fixture.share.ModuleProviders(path) == 1);
    auto walker = fixture.main.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.main.world->Tick(Frame));
    CHECK(fixture.IntIs(*fixture.main.world, walker.Value(), WalkerTraceId, 123));
}

} // namespace script_world_share_tests_file
