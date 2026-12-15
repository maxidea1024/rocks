#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <stdio.h>

// travel 시험이다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.1절 g1): `EndWorld(world, Travel)`은
// runtime·VM session·모듈·클래스 등록을 남기고 다음 World의 BindWorld가 그 Registry에 다시 묶는다.
// 다른 TypeRegistry의 World 거부, 묶이지 않은 동안 더한 모듈의 다음 묶기 등록(실패하면 목록에서
// 빠짐), 묶인 동안 Close 거부, travel 뒤 Close를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_travel_tests_file {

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
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Trace", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false }
] })json";

// travel 사이에 더하는 두 번째 모듈이다(Awake만 센다).
constexpr StringView ExtraProgram = R"(class Hopper : Actor {
    var Trace: int = 0;

    on Awake() {
        Trace = Trace * 10 + 7;
    }
}
)";

constexpr StringView ExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Hopper", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Hopper.Trace", "id": "00000000000000000000000000000a21", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xa01};
constexpr Guid WalkerTraceId{0, 0xa11};
constexpr TypeId HopperType{0, 0xa02};
constexpr Guid HopperTraceId{0, 0xa21};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session →
// 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          extraCompiled(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        extra = extraCompiled.Build(schema.View(), ExtraProgram, "Extra.spark", ExtraManifest);
        if (module == nullptr || extra == nullptr) {
            return FailWith("compile", module == nullptr ? compiled.FirstDiagnostic()
                                                         : extraCompiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World 하나를 만든다(창은 이 fixture의 session을 돌려준다).
    UniquePtr<World> Make(uint64 context, TypeRegistry* registry = nullptr) noexcept {
        WorldDesc desc;
        desc.name = "Travel";
        desc.context = {0x5452564cull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator,
                                                 registry != nullptr ? *registry : types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // 지금 World를 travel로 끝낸다(Shutdown → EndWorld(Travel) → 소멸).
    bool TravelOut() noexcept {
        if (!world->Shutdown() || !session.EndWorld(*world, ScriptWorldEnd::Travel)) {
            return FailWith("travel", "end");
        }

        world.Reset();
        return true;
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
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

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    Compiled extraCompiled;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::BytecodeModule* extra = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// travel은 runtime·VM session·클래스 등록을 남긴다: 다음 World가 같은 runtime에 다시 묶이고 같은
// 클래스의 hook이 돌며 VM 프레임 수가 이어진다.
TEST(ScriptWorld_TravelKeepsSession) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime != nullptr);
    auto first = fixture.world->SpawnActor(WalkerType);
    REQUIRE(first);
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntIs(first.Value(), WalkerTraceId, 123));
    const uint64 frame = runtime->Session().Frame();

    REQUIRE(fixture.TravelOut());
    CHECK(fixture.session.Runtime() == runtime);
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(!runtime->Bound());
    CHECK(runtime->Session().AttachedCount() == 0);
    CHECK(runtime->ClassCount() == 1);

    fixture.world = fixture.Make(2);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.session.Runtime() == runtime);
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    CHECK(runtime->Bound());
    auto second = fixture.world->SpawnActor(WalkerType);
    REQUIRE(second);
    CHECK(fixture.IntIs(second.Value(), WalkerTraceId, 12));
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.IntIs(second.Value(), WalkerTraceId, 123));
    CHECK(runtime->Session().Frame() > frame);
    CHECK(logs.Warnings() == 0);
}

// 다시 묶기 규칙: 묶인 동안 Close는 거부, 다른 TypeRegistry의 World는 묶지 않는다. travel 사이에
// 더한 모듈은 다음 묶기에 등록되고, 등록에 실패한 모듈(같은 모듈 두 번)은 목록에서 빠지며 그
// World는 묶이지 않는다. travel 뒤 Close가 runtime을 끝낸다.
TEST(ScriptWorld_TravelRebindRules) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.Close().Error() == ErrorCode::InvalidArgument);
    REQUIRE(fixture.TravelOut());
    uint32 expectedWarnings = 1;

    // 다른 TypeRegistry의 World는 묶지 않는다(World 초기화 실패).
    {
        TypeRegistry otherTypes(fixture.allocator);
        ModuleRegistration otherModules(otherTypes, fixture.allocator);
        REQUIRE(RegisterWorldTypes(otherModules));
        REQUIRE(RegisterScriptWorldTypes(otherModules));
        {
            UniquePtr<World> foreign = fixture.Make(3, &otherTypes);
            REQUIRE(foreign);
            CHECK(foreign->Initialize().Error() == ErrorCode::InvalidArgument);
            CHECK(fixture.session.BoundWorld() == nullptr);
            CHECK(foreign->Shutdown().IsOk());
        }

        CHECK(otherModules.Unregister().IsOk());
    }

    CHECK(logs.Contains("another type registry"));
    expectedWarnings += 2; // runtime 거부 + World 초기화 실패

    // travel 사이에 더한 모듈은 다음 묶기에 등록된다.
    REQUIRE(fixture.session.AddModule(*fixture.extra, fixture.reason));
    CHECK(fixture.session.ModuleCount() == 2);
    CHECK(fixture.session.Runtime()->ClassCount() == 1);
    fixture.world = fixture.Make(4);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(fixture.session.Runtime()->ClassCount() == 2);
    auto hopper = fixture.world->SpawnActor(HopperType);
    REQUIRE(hopper);
    CHECK(fixture.IntIs(hopper.Value(), HopperTraceId, 7));
    REQUIRE(fixture.TravelOut());

    // 등록에 실패하는 모듈(같은 경로 두 번)은 다음 묶기에서 목록에서 빠지고 그 World는 묶이지
    // 않는다. 그 다음 World는 묶인다.
    REQUIRE(fixture.session.AddModule(*fixture.extra, fixture.reason));
    CHECK(fixture.session.ModuleCount() == 3);
    {
        UniquePtr<World> refused = fixture.Make(5);
        REQUIRE(refused);
        CHECK(!refused->Initialize());
        CHECK(fixture.session.BoundWorld() == nullptr);
        CHECK(fixture.session.ModuleCount() == 2);
        CHECK(refused->Shutdown().IsOk());
    }

    CHECK(logs.Contains("dropped a module group of 1 added while unbound"));
    fixture.world = fixture.Make(6);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());

    // travel 뒤 Close는 runtime을 끝낸다(클래스 등록도 풀린다).
    REQUIRE(fixture.TravelOut());
    REQUIRE(fixture.session.Close());
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(fixture.session.ModuleCount() == 2);
    CHECK(logs.Warnings() >= expectedWarnings);
}

// 묶인 World의 파괴가 외부 보유로 미뤄진 동안(Shutdown이 TearingDown에서 멈춤) 새 World는 묶이지
// 않고 원인 문장을 남긴다. 보유를 풀고 정리를 끝낸 뒤에는 다음 World가 묶인다(34장 e-D7 S1·e3-D9).
TEST(ScriptWorld_TravelRefusedWhileDestroyIsDeferred) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    {
        auto borrow = fixture.world->Resolve<Actor>(walker.Value());
        REQUIRE(borrow);
        CHECK(fixture.world->Shutdown().Error() == ErrorCode::Busy);
        CHECK(fixture.world->State() == WorldState::TearingDown);
        CHECK(fixture.session.BoundWorld() == fixture.world.Get());

        UniquePtr<World> next = fixture.Make(2);
        REQUIRE(next);
        CHECK(next->Initialize().Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.session.BoundWorld() == fixture.world.Get());
        CHECK(next->Shutdown().IsOk());
    }

    CHECK(logs.Contains("the script session is still bound to World Travel, whose destruction is "
                        "deferred (an outside hold, or a tick or hook still running); let that "
                        "destruction finish before opening another World"));
    REQUIRE(fixture.TravelOut());
    fixture.world = fixture.Make(3);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
}

// 바깥 생성 허가(LevelPackage 6.7절)로 Shutdown이 Busy인 World는 EndPlay 뒤 상태(Initialized)에
// 머문다. 그 동안에도 새 World는 미룬 파괴 문장으로 거부되고, 허가를 놓고 끝낸 뒤에는 묶인다(EI6e3a
// 리뷰 S1).
TEST(ScriptWorld_TravelRefusedWhileExternalCreationHoldsTheWorld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    {
        auto permit = fixture.world->BeginExternalCreation();
        REQUIRE(permit);
        REQUIRE(fixture.world->EndPlay(EndPlayReason::LevelTransition));
        CHECK(fixture.world->Shutdown().Error() == ErrorCode::Busy);
        CHECK(fixture.world->State() == WorldState::Initialized);
        CHECK(fixture.world->ShutdownRequested());

        UniquePtr<World> next = fixture.Make(2);
        REQUIRE(next);
        CHECK(next->Initialize().Error() == ErrorCode::InvalidArgument);
        CHECK(fixture.session.BoundWorld() == fixture.world.Get());
        CHECK(next->Shutdown().IsOk());
    }

    CHECK(logs.Contains("whose destruction is deferred (an outside hold"));
    REQUIRE(fixture.TravelOut());
    fixture.world = fixture.Make(3);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
}

// 끝나지 않은 World에 묶인 session은 두 번째 World를 일반 문장(EndWorld를 먼저)으로 거부한다.
TEST(ScriptWorld_SecondLiveWorldIsRefused) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(!fixture.world->ShutdownRequested());
    UniquePtr<World> next = fixture.Make(2);
    REQUIRE(next);
    CHECK(next->Initialize().Error() == ErrorCode::InvalidArgument);
    CHECK(next->Shutdown().IsOk());
    CHECK(logs.Contains("a session serves one World at a time; end the bound World with EndWorld "
                        "first"));
    CHECK(!logs.Contains("whose destruction is deferred"));
}

} // namespace script_world_travel_tests_file
