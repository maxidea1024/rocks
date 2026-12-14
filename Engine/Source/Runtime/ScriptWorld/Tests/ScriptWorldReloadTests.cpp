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
#include <stdio.h>

// ScriptSession reload(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 EI6a2 — a-D6·a-D7, 32.7절
// EI6b1)의 시험이다: World에서 요청하면 프레임 끝에 적용된다(그 프레임 Tick은 옛 본문, 다음 프레임
// 새 본문), 묶이지 않은 session은 BindWorld가 묶기 전에 적용한다, fault로 멈춘 외부 Tick이 reload
// 뒤 되살아난다, 기본값 변경(R2)은 World Actor의 revision을 바꾼다, 거부는 이전 revision을 두고
// 결과·관찰자·로그로 알린다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_reload_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Tick마다 Steps에 Step()을 더한다. Fail이면 0 나눗셈으로 Tick fault를 낸다(Tick 중지).
constexpr StringView ProgramV1 = R"(class Walker : Actor {
    var Steps: int = 0;
    var Zero: int = 0;
    var Fail = false;

    on Tick() {
        Steps = Steps + Step();
        if (Fail) {
            Steps = Math.Div(Steps, Zero);
        }
    }

    fn Step(): int {
        return 1;
    }
}
)";

// 본문만 바꾼 revision이다(R1).
constexpr StringView ProgramV2 = R"(class Walker : Actor {
    var Steps: int = 0;
    var Zero: int = 0;
    var Fail = false;

    on Tick() {
        Steps = Steps + Step();
        if (Fail) {
            Steps = Math.Div(Steps, Zero);
        }
    }

    fn Step(): int {
        return 10;
    }
}
)";

// 기본값을 바꾼 revision이다(R2).
constexpr StringView ProgramDefault = R"(class Walker : Actor {
    var Steps: int = 5;
    var Zero: int = 0;
    var Fail = false;

    on Tick() {
        Steps = Steps + Step();
        if (Fail) {
            Steps = Math.Div(Steps, Zero);
        }
    }

    fn Step(): int {
        return 10;
    }
}
)";

// `on Start`를 더한 revision이다(수명 hook 변경 — EI6b2라 거부).
constexpr StringView ProgramHook = R"(class Walker : Actor {
    var Steps: int = 0;
    var Zero: int = 0;
    var Fail = false;

    on Start() {
        Steps = Steps + 100;
    }

    on Tick() {
        Steps = Steps + Step();
        if (Fail) {
            Steps = Math.Div(Steps, Zero);
        }
    }

    fn Step(): int {
        return 10;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Zero", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Fail", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xc01};
constexpr Guid StepsId{0, 0xc11};
constexpr Guid FailId{0, 0xc13};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// reload 관찰자 기록이다.
struct Observed {
    uint32 count = 0;
    ErrorCode error = ErrorCode::None;
    uint32 modules = 0;
};

void ObserveReload(void* context, const ScriptSessionReload& result) noexcept {
    Observed& observed = *static_cast<Observed*>(context);
    ++observed.count;
    observed.error = result.error;
    observed.modules = result.report.modules;
}

// 타입·컴파일(세 revision)·session·World 하나다. 소멸은 World Shutdown → EndWorld → World 소멸 →
// session Close → 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), first(allocator),
          second(allocator), defaults(allocator), hook(allocator), session(allocator),
          reason(allocator) {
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

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", Manifest);
        v2 = second.Build(schema.View(), ProgramV2, "Main.spark", Manifest);
        changed = defaults.Build(schema.View(), ProgramDefault, "Main.spark", Manifest);
        hooked = hook.Build(schema.View(), ProgramHook, "Main.spark", Manifest);
        if (v1 == nullptr || v2 == nullptr || changed == nullptr || hooked == nullptr) {
            return FailWith("compile", v1 == nullptr        ? first.FirstDiagnostic()
                                       : v2 == nullptr      ? second.FirstDiagnostic()
                                       : changed == nullptr ? defaults.FirstDiagnostic()
                                                            : hook.FirstDiagnostic());
        }

        session.SetReloadObserver(&ObserveReload, &observed);
        return session.AddModule(*v1, reason) || FailWith("module", reason.View());
    }

    // World를 만든다(시작하지 않는다).
    bool Create() noexcept {
        WorldDesc desc;
        desc.name = "Reload";
        desc.context = {0x524c4f44ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return true;
    }

    bool Open() noexcept {
        return Create() &&
               ((world->Initialize() && world->BeginPlay()) || FailWith("world", "start"));
    }

    bool Tick() noexcept {
        return static_cast<bool>(world->Tick(Frame)) || FailWith("world", "tick");
    }

    bool Request(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const program[] = {module};
        return static_cast<bool>(
                   session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
               FailWith("reload", "request");
    }

    bool StepsAre(ObjectHandle object, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{StepsId};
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

    int64 Steps(ObjectHandle object) noexcept {
        FieldValue value(allocator);
        const PathStep step{StepsId};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    Result<void> WriteFail(ObjectHandle object, bool flag) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Bool;
        value.boolean = flag;
        const PathStep step{FailId};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled first;
    Compiled second;
    Compiled defaults;
    Compiled hook;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* v2 = nullptr;
    const sparks::BytecodeModule* changed = nullptr;
    const sparks::BytecodeModule* hooked = nullptr;
    ScriptSession session;
    UniquePtr<World> world;
    StringBuilder<256> reason;
    Observed observed;
    bool prepared = false;
};

} // namespace

// World에서 요청하면 그 프레임 Tick은 옛 본문이고 프레임 끝에 적용돼 다음 프레임부터 새 본문이다.
// 필드 값은 그대로이고 결과는 LastReload·관찰자로 한 번 알린다.
TEST(ScriptWorld_ReloadAppliesAtFrameEnd) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 1));

    REQUIRE(fixture.Request(fixture.v2));
    CHECK(fixture.session.ReloadPending());
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 2));
    CHECK(!fixture.session.ReloadPending());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.observed.error == ErrorCode::None);
    CHECK(fixture.observed.modules == 1);
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.vm.instances == 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 12));

    // 요청이 없는 프레임은 다시 알리지 않는다.
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.count == 1);
    CHECK(logs.Warnings() == 0);
}

// Tick fault로 멈춘 외부 Tick(등록이 빠졌다)이 그 모듈의 reload 뒤 되살아나 새 본문으로 돈다.
TEST(ScriptWorld_ReloadRestoresStoppedTicks) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    const uint32 base = world.Stats().ticks.registered;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base + 1);

    REQUIRE(fixture.WriteFail(walker.Value(), true));
    REQUIRE(fixture.Tick());
    CHECK(world.Stats().ticks.registered == base);
    const int64 stopped = fixture.Steps(walker.Value());
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), stopped));

    REQUIRE(fixture.WriteFail(walker.Value(), false));
    REQUIRE(fixture.Request(fixture.v2));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(world.Stats().ticks.registered == base + 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), stopped + 10));
    CHECK(!logs.Contains("could not restore"));
}

// 묶이지 않은 session의 요청은 BindWorld가 묶기 전에 적용한다(목록만 바꾼다 — 새 bytecode를
// 등록한다).
TEST(ScriptWorld_ReloadBeforeBind) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Request(fixture.v2));
    REQUIRE(fixture.Open());
    CHECK(!fixture.session.ReloadPending());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.observed.modules == 1);
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 10));
}

// R2(32.7절 EI6b1): 기본값을 바꾼 revision은 프레임 끝에 World Actor의 TypeSchema revision을
// 바꾼다. 쓴 필드는 그대로, 새 Actor는 새 기본값이고 외부 Tick 등록은 그대로다.
TEST(ScriptWorld_ReloadRevisionInWorld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    const uint32 ticks = world.Stats().ticks.registered;
    CHECK(fixture.StepsAre(walker.Value(), 1));

    REQUIRE(fixture.Request(fixture.changed));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 2));
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.typeRevisions == 1);
    CHECK(fixture.session.LastReload().report.replacedObjects == 1);
    CHECK(fixture.session.LastReload().report.pendingReplacements == 0);
    CHECK(world.Stats().ticks.registered == ticks);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 12));

    auto fresh = world.SpawnActor(WalkerType);
    REQUIRE(fresh);
    CHECK(fixture.StepsAre(fresh.Value(), 5));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(fresh.Value(), 15));
    CHECK(fixture.StepsAre(walker.Value(), 22));
    CHECK(logs.Warnings() == 0);
}

// 거부: 수명 hook을 바꾼 revision은 Unsupported(원인 — EI6b2, 관찰자·Error 로그)이고 이전
// revision이 돈다. 요청은 비워져 다음 프레임에 되풀이하지 않는다. 빈 요청·모듈 목록 변경도
// 거부한다.
TEST(ScriptWorld_ReloadRefusalKeepsRevision) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Request(fixture.hooked));
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.observed.error == ErrorCode::Unsupported);
    CHECK(fixture.session.LastReload().reason.Find(
              "EI6b2 handles that", StringComparison::CaseSensitive) != StringView::NotFound);
    CHECK(!fixture.session.ReloadPending());
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.StepsAre(walker.Value(), 2));
    CHECK(logs.Contains("Sparks reload rejected (Unsupported)"));

    CHECK(fixture.session
              .RequestReload(Span<const sparks::BytecodeModule* const>(),
                             sparks::VmReloadExecutions::Cancel)
              .Error() == ErrorCode::InvalidArgument);
    const sparks::BytecodeModule* const twice[] = {fixture.v2, fixture.v2};
    REQUIRE(fixture.session.RequestReload(twice, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.error == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("the module list changed"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 4));
}

} // namespace script_world_reload_tests_file
