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
// 뒤 되살아난다, 기본값 변경(R2)은 World Actor의 revision을 바꾼다, 수명 hook·`@tick` 변경(32.9절
// EI6b2)은 외부 Tick 등록·설정을 새 revision에 맞춘다, 거부는 이전 revision을 두고 결과·관찰자·
// 로그로 알린다.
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

// `on Tick`을 지운 revision이다(EI6b2).
constexpr StringView ProgramNoTick = R"(class Walker : Actor {
    var Steps: int = 0;
    var Zero: int = 0;
    var Fail = false;

    fn Step(): int {
        return 1;
    }
}
)";

// Tick에 `@tick` Interval을 준 revision이다(EI6b2).
constexpr StringView ProgramSlow = R"(class Walker : Actor {
    var Steps: int = 0;
    var Zero: int = 0;
    var Fail = false;

    @tick(Interval: 0.5)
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

// 모듈 목록 변경(29장 32.26절 b6-D6)에서 더하고 지우는 모듈이다.
constexpr StringView ExtraProgram = R"(class Sparkle : Actor {
    var Glow: int = 0;

    on Tick() {
        Glow = Glow + 1;
    }
}
)";

constexpr StringView ExtraManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Sparkle", "id": "00000000000000000000000000000c03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Sparkle.Glow", "id": "00000000000000000000000000000c21", "aliases": [], "retired": false }
] })json";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Walker", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Steps", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Zero", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Walker.Fail", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false }
] })json";

constexpr TypeId WalkerType{0, 0xc01};
constexpr Guid StepsId{0, 0xc11};
constexpr Guid FailId{0, 0xc13};
// Walker와 같은 타입 ID를 써서 등록하지 못하는 Extra다.
constexpr StringView ClashManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Extra.Sparkle", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Extra.Sparkle.Glow", "id": "00000000000000000000000000000c21", "aliases": [], "retired": false }
] })json";
constexpr TypeId SparkleType{0, 0xc03};
constexpr Guid GlowId{0, 0xc21};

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
          second(allocator), defaults(allocator), noTick(allocator), slow(allocator),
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

        v1 = first.Build(schema.View(), ProgramV1, "Main.spark", Manifest);
        v2 = second.Build(schema.View(), ProgramV2, "Main.spark", Manifest);
        changed = defaults.Build(schema.View(), ProgramDefault, "Main.spark", Manifest);
        untick = noTick.Build(schema.View(), ProgramNoTick, "Main.spark", Manifest);
        slowed = slow.Build(schema.View(), ProgramSlow, "Main.spark", Manifest);
        extra = extraCompiled.Build(schema.View(), ExtraProgram, "Extra.spark", ExtraManifest);
        const Compiled* const all[] = {&first, &second, &defaults, &noTick, &slow, &extraCompiled};
        const sparks::BytecodeModule* const built[] = {v1, v2, changed, untick, slowed, extra};
        for (usize at = 0; at < sizeof(built) / sizeof(built[0]); ++at) {
            if (built[at] == nullptr) {
                return FailWith("compile", all[at]->FirstDiagnostic());
            }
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

    // module과 Extra 두 모듈 프로그램을 요청한다.
    bool RequestWithExtra(const sparks::BytecodeModule* module) noexcept {
        const sparks::BytecodeModule* const program[] = {module, extra};
        return static_cast<bool>(
                   session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) ||
               FailWith("reload", "request");
    }

    // travel처럼 World를 끝낸다(runtime은 남는다 — 다음 Open이 다시 묶는다).
    bool Leave() noexcept {
        if (!world->Shutdown() || !session.EndWorld(*world, ScriptWorldEnd::Travel)) {
            return FailWith("travel", "end");
        }

        world.Reset();
        return true;
    }

    int64 Glow(ObjectHandle object) noexcept {
        FieldValue value(allocator);
        const PathStep step{GlowId};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool ReasonHas(StringView fragment) noexcept {
        const StringView reason = session.LastReload().reason;
        return reason.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound ||
               FailWith("reason", reason);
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

    // Actor의 저장된 Tick 간격이다(닿지 못하면 -1).
    double Interval(ObjectHandle actor) noexcept {
        auto read = world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.GetTickSettings().intervalSeconds; });
        return read ? read.Value() : -1.0;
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
    Compiled noTick;
    Compiled slow;
    Compiled extraCompiled;
    const sparks::BytecodeModule* v1 = nullptr;
    const sparks::BytecodeModule* v2 = nullptr;
    const sparks::BytecodeModule* changed = nullptr;
    const sparks::BytecodeModule* untick = nullptr;
    const sparks::BytecodeModule* slowed = nullptr;
    const sparks::BytecodeModule* extra = nullptr;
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
    // runtime이 없으면 옛 bytecode를 쥘 곳이 없다(34장 e3-D10).
    CHECK(!fixture.session.HoldsReplacedBytecode());
    REQUIRE(fixture.Open());
    CHECK(!fixture.session.HoldsReplacedBytecode());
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
    // revision을 바꾼 클래스 목록(35-EI6f.ko.md 32.102절 f3-D6)은 Walker 하나다.
    REQUIRE(fixture.session.LastReload().revisedTypes.Size() == 1);
    CHECK(fixture.session.LastReload().revisedTypes[0] == WalkerType);
    CHECK(fixture.session.Runtime()->LastRevisedTypes().Size() == 1);
    CHECK(fixture.session.LastReload().report.replacedObjects == 1);
    CHECK(fixture.session.LastReload().report.pendingReplacements == 0);
    CHECK(world.Stats().ticks.registered == ticks);
    {
        // 옛 revision 보유는 runtime 네 수의 합이다(e3-D10).
        const ScriptRuntime& runtime = *fixture.session.Runtime();
        const bool holds = runtime.RetiredModules() != 0 || runtime.RetiredClassRecords() != 0 ||
                           runtime.RetiredValueRecords() != 0 || runtime.PendingReplacements() != 0;
        CHECK(fixture.session.HoldsReplacedBytecode() == holds);
    }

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

// 수명 hook·`@tick` 변경(32.9절 EI6b2): Tick을 지운 revision은 프레임 끝에 외부 Tick 등록을 빼고,
// 되살린 revision은 다시 등록한다(그 프레임은 돌지 않고 다음 프레임부터). `@tick` Interval은 바꾸지
// 않은 저장 값을 따라가고, 실행 중 바꾼 값은 둔다.
TEST(ScriptWorld_ReloadHookRevision) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    World& world = *fixture.world;
    const uint32 base = world.Stats().ticks.registered;
    auto walker = world.SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 1));
    CHECK(world.Stats().ticks.registered == base + 1);

    REQUIRE(fixture.Request(fixture.untick));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.typeRevisions == 1);
    CHECK(fixture.session.LastReload().report.replacedObjects == 1);
    CHECK(fixture.StepsAre(walker.Value(), 2));
    CHECK(world.Stats().ticks.registered == base);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 2));

    REQUIRE(fixture.Request(fixture.v1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(world.Stats().ticks.registered == base + 1);
    CHECK(fixture.StepsAre(walker.Value(), 2));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 3));

    // `@tick` Interval: 저장 값(기본 0)이 옛 실효값이라 새 값을 따라간다. 새 Actor도 같다.
    REQUIRE(fixture.Request(fixture.slowed));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.Interval(walker.Value()) == 0.5);
    CHECK(world.Stats().ticks.registered == base + 1);
    auto other = world.SpawnActor(WalkerType);
    REQUIRE(other);
    CHECK(fixture.Interval(other.Value()) == 0.5);

    // 실행 중 바꾼 값은 둔다. 바꾸지 않은 Actor는 지정이 빠지면 기본값으로 돌아간다.
    REQUIRE(world.SetTickInterval(walker.Value(), 0.25));
    REQUIRE(fixture.Request(fixture.v1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.replacedObjects == 2);
    CHECK(fixture.Interval(walker.Value()) == 0.25);
    CHECK(fixture.Interval(other.Value()) == 0.0);
    CHECK(world.Stats().ticks.registered == base + 2);
    const int64 steps = fixture.Steps(other.Value());
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(other.Value(), steps + 1));
    CHECK(fixture.types.Stats().retiredTypes == 0);
    CHECK(logs.Warnings() == 0);
}

// 거부: instance가 있는 클래스의 모듈을 빼는 요청은 InvalidArgument(원인 — 관찰자·Error 로그)이고
// 이전 revision이 돈다(기반 변경은 World에서 재생성된다 — ScriptWorldRegenerationTests). 요청은
// 비워져 다음 프레임에 되풀이하지 않는다. 빈 요청·겹친 경로도 거부한다.
TEST(ScriptWorld_ReloadRefusalKeepsRevision) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Request(fixture.extra));
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.observed.error == ErrorCode::Unsupported);
    CHECK(fixture.ReasonHas("has instances (they need a respawn)"));
    // 거부는 revision을 바꾸지 않았다(f3-D6).
    CHECK(fixture.session.LastReload().revisedTypes.IsEmpty());
    CHECK(fixture.session.Runtime()->LastRevisedTypes().IsEmpty());
    CHECK(!fixture.session.ReloadPending());
    CHECK(fixture.session.ModuleCount() == 1);
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.count == 1);
    CHECK(fixture.StepsAre(walker.Value(), 2));
    CHECK(logs.Contains("Sparks reload rejected (Unsupported)"));

    const sparks::BytecodeModule* const missing[] = {nullptr};
    CHECK(fixture.session.RequestReload(missing, sparks::VmReloadExecutions::Cancel).Error() ==
          ErrorCode::InvalidArgument);
    const sparks::BytecodeModule* const twice[] = {fixture.v2, fixture.v2};
    REQUIRE(fixture.session.RequestReload(twice, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Tick());
    CHECK(fixture.observed.error == ErrorCode::InvalidArgument);
    CHECK(logs.Contains("module 'Main' is requested twice"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 4));
}

// 모듈 목록 변경(29장 32.26절 b6-D6): 묶인 session의 요청에 새 경로가 있으면 프레임 끝에 runtime이
// 등록하고(다음 프레임부터 그 클래스 Actor를 만든다), 빠진 경로는 지운다 — 그 클래스 Actor가
// 있으면 거부(이전 목록), 파괴한 뒤에는 지운다.
TEST(ScriptWorld_ReloadAddsAndRemovesModule) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    CHECK(!fixture.world->SpawnActor(SparkleType));

    REQUIRE(fixture.RequestWithExtra(fixture.v1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.addedModules == 1);
    CHECK(fixture.session.ModuleCount() == 2);
    auto sparkle = fixture.world->SpawnActor(SparkleType);
    REQUIRE(sparkle);
    REQUIRE(fixture.Tick());
    CHECK(fixture.Glow(sparkle.Value()) == 1);

    REQUIRE(fixture.Request(fixture.v1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::Unsupported);
    CHECK(fixture.ReasonHas("has instances (they need a respawn)"));
    CHECK(fixture.session.ModuleCount() == 2);
    CHECK(fixture.Glow(sparkle.Value()) == 2);

    REQUIRE(fixture.world->DestroyActor(sparkle.Value()));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Request(fixture.v2));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.removedModules == 1);
    CHECK(fixture.session.LastReload().report.modules == 1);
    CHECK(fixture.session.ModuleCount() == 1);
    CHECK(!fixture.world->SpawnActor(SparkleType));
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 15));
}

// 묶이지 않은 동안의 목록 변경: runtime이 없으면 목록만 바꾸고(다음 묶기가 프로그램 순으로
// 등록한다), travel로 runtime이 남았으면 다시 묶은 직후에 runtime이 더하고 지운다.
TEST(ScriptWorld_ReloadModuleListUnbound) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.RequestWithExtra(fixture.v2));
    REQUIRE(fixture.Open());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.addedModules == 1);
    CHECK(fixture.session.LastReload().report.modules == 1);
    CHECK(fixture.session.ModuleCount() == 2);
    auto sparkle = fixture.world->SpawnActor(SparkleType);
    REQUIRE(sparkle);
    REQUIRE(fixture.Tick());
    CHECK(fixture.Glow(sparkle.Value()) == 1);

    // travel 사이에 Extra를 지운다(남은 runtime이 지운다 — 객체는 World와 함께 없어졌다).
    REQUIRE(fixture.Leave());
    REQUIRE(fixture.Request(fixture.v1));
    REQUIRE(fixture.Open());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.removedModules == 1);
    CHECK(fixture.session.ModuleCount() == 1);
    CHECK(!fixture.world->SpawnActor(SparkleType));
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 1));

    // travel 사이에 다시 더한다(다시 묶은 직후에 등록한다).
    REQUIRE(fixture.Leave());
    REQUIRE(fixture.RequestWithExtra(fixture.v1));
    REQUIRE(fixture.Open());
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.ModuleCount() == 2);
    auto again = fixture.world->SpawnActor(SparkleType);
    REQUIRE(again);
    REQUIRE(fixture.Tick());
    CHECK(fixture.Glow(again.Value()) == 1);
}

// travel 사이에 요청한 프로그램을 등록할 수 없으면 그 reload만 거부되고 World는 이전 프로그램으로
// 열린다(Docs/Design/SparksRelease.ko.md 7.4절).
TEST(ScriptWorld_RefusedReloadBetweenWorldsKeepsTheWorld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    Compiled clash(fixture.allocator);
    const sparks::BytecodeModule* const broken =
        clash.Build(fixture.schema.View(), ExtraProgram, "Extra.spark", ClashManifest);
    REQUIRE(broken != nullptr);
    REQUIRE(fixture.Leave());
    const sparks::BytecodeModule* const program[] = {fixture.v2, broken};
    REQUIRE(fixture.session.RequestReload(program, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Open());
    CHECK(!fixture.session.ReloadPending());
    CHECK(fixture.session.LastReload().error != ErrorCode::None);
    CHECK(fixture.session.ModuleCount() == 1);
    auto walker = fixture.world->SpawnActor(WalkerType);
    REQUIRE(walker);
    REQUIRE(fixture.Tick());
    CHECK(fixture.StepsAre(walker.Value(), 1));
}

} // namespace script_world_reload_tests_file
