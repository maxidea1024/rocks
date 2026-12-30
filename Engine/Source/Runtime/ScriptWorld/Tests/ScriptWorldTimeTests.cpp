#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksVm/VmHost.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <World/WorldSettingsValues.h>
#include <stdio.h>

// 시간 문맥 시험이다(Docs/Design/ScriptRuntime/22-EI5e.ko.md 26.2절 e-D3·D4): `Time.X`는 session이
// 묶은 World 시계의 값이다(Delta·UiDelta·Frame은 마지막 Tick의 스텝 계획, FixedDelta는 고정 스텝
// 정책, GameSeconds는 World 게임 시간 누적). 첫 Tick 전에는 FixedDelta 말고 0이고, travel한 새
// World는 0부터 센다. `Time.Dilation`·`Time.SetDilation`은 게임 시계 배율이다(26.6절 w6-D4).
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_time_tests_file {

namespace {

constexpr double FixedStep = 1.0 / 60.0;
constexpr double RealDelta = 1.0 / 30.0;
constexpr double DoubledScale = 2.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

// Awake는 첫 Tick 전 값을, Tick은 그 Tick의 값과 hook 인자 dt를 담는다.
constexpr StringView Program = R"(class Keeper : WorldService {
    var AwakeDelta: float = -1.0;
    var AwakeFixed: float = -1.0;
    var AwakeUi: float = -1.0;
    var AwakeGame: float = -1.0;
    var AwakeFrame: int = -1;
    var Delta: float = -1.0;
    var Fixed: float = -1.0;
    var Ui: float = -1.0;
    var Game: float = -1.0;
    var Frame: int = -1;
    var TickDt: float = -1.0;

    on Awake() {
        AwakeDelta = Time.Delta;
        AwakeFixed = Time.FixedDelta;
        AwakeUi = Time.UiDelta;
        AwakeGame = Time.GameSeconds;
        AwakeFrame = Time.Frame;
    }

    on Tick(dt: float) {
        TickDt = dt;
        Delta = Time.Delta;
        Fixed = Time.FixedDelta;
        Ui = Time.UiDelta;
        Game = Time.GameSeconds;
        Frame = Time.Frame;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeDelta", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeFixed", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeUi", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeGame", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeFrame", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Delta", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Fixed", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Ui", "id": "00000000000000000000000000000d23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Game", "id": "00000000000000000000000000000d24", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Frame", "id": "00000000000000000000000000000d25", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.TickDt", "id": "00000000000000000000000000000d26", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Keeper"] })";

constexpr Guid AwakeDeltaId{0, 0xd11};
constexpr Guid AwakeFixedId{0, 0xd12};
constexpr Guid AwakeUiId{0, 0xd13};
constexpr Guid AwakeGameId{0, 0xd14};
constexpr Guid AwakeFrameId{0, 0xd15};
constexpr Guid DeltaId{0, 0xd21};
constexpr Guid FixedId{0, 0xd22};
constexpr Guid UiId{0, 0xd23};
constexpr Guid GameId{0, 0xd24};
constexpr Guid FrameId{0, 0xd25};
constexpr Guid TickDtId{0, 0xd26};

// 시간 배율 프로그램이다: Tick마다 그 프레임 Delta와 지금 배율을 읽고 Requested로 배율을 바꾼다.
constexpr StringView DilationProgram = R"(class Pacer : WorldService {
    var Requested: float = 0.5;
    var Delta: float = -1.0;
    var Seen: float = -1.0;
    var Applied: float = -1.0;
    var After: float = -1.0;

    on Tick() {
        Delta = Time.Delta;
        Seen = Time.Dilation;
        Applied = Time.SetDilation(Requested);
        After = Time.Dilation;
    }
}
)";

constexpr StringView DilationManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Pacer", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pacer.Requested", "id": "00000000000000000000000000000d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pacer.Delta", "id": "00000000000000000000000000000d33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pacer.Seen", "id": "00000000000000000000000000000d34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pacer.Applied", "id": "00000000000000000000000000000d35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Pacer.After", "id": "00000000000000000000000000000d36", "aliases": [], "retired": false }
] })json";

constexpr StringView DilationPackage =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Pacer"] })";

constexpr Guid RequestedId{0, 0xd32};
constexpr Guid PacerDeltaId{0, 0xd33};
constexpr Guid SeenId{0, 0xd34};
constexpr Guid AppliedId{0, 0xd35};
constexpr Guid AfterId{0, 0xd36};

constexpr double HalfScale = 0.5;
constexpr double TooFast = 5000.0;

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 타입·컴파일·session 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session → 타입 순이다.
struct Fixture {
    Fixture(StringView program = Program, StringView manifest = Manifest,
            StringView package = Package) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare(program, manifest, package);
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

    bool Prepare(StringView program, StringView manifest, StringView package) noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest, package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World 하나를 만들어 시작한다(고정 스텝 FixedStep).
    bool Start(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Clocks";
        desc.context = {0x54494d45ull, context};
        desc.timeStep = {FixedStep, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "make");
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        return true;
    }

    // travel처럼 World를 끝내고(runtime은 남는다) 새 World를 시작한다.
    bool Travel(uint64 context) noexcept {
        if (!world->Shutdown() || !session.EndWorld(*world, ScriptWorldEnd::Travel)) {
            return FailWith("travel", "end");
        }

        world.Reset();
        return Start(context);
    }

    ObjectHandle Keeper() noexcept {
        ScriptWorldSubsystem* subsystem = world->GetSubsystem<ScriptWorldSubsystem>();
        return subsystem != nullptr && subsystem->ServiceCount() == 1 ? subsystem->Service(0)
                                                                      : ObjectHandle{};
    }

    Result<FieldValue> Read(Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), Keeper(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    bool WriteReal(Guid id, double real) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Float64;
        value.float64 = real;
        const PathStep step{id};
        if (auto written = PathWrite(world->Objects(), world->Access(), Keeper(),
                                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !written) {
            return FailWith("write", ErrorCodeName(written.Error()));
        }

        return true;
    }

    bool RealIs(Guid id, double expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value().float64 != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %.17g expected %.17g", read.Value().float64,
                     expected);
            return FailWith("real", StringView(text));
        }

        return true;
    }

    bool IntIs(Guid id, int64 expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value().signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(read.Value().signedInteger));
            return FailWith("int", StringView(text));
        }

        return true;
    }

    bool Tick(double realDelta = RealDelta) noexcept {
        return world->Tick(realDelta).IsOk() ? true : FailWith("tick", "failed");
    }

    // Tick이 읽은 값이 expected다(FixedDelta는 늘 FixedStep, hook dt는 Delta와 같다).
    bool TickRead(double delta, double ui, double game, int64 frame) noexcept {
        return RealIs(DeltaId, delta) && RealIs(TickDtId, delta) && RealIs(FixedId, FixedStep) &&
               RealIs(UiId, ui) && RealIs(GameId, game) && IntIs(FrameId, frame);
    }

    // Awake가 읽은 값이 첫 Tick 전 값이다(FixedDelta 말고 0).
    bool AwakeReadZero() noexcept {
        return RealIs(AwakeDeltaId, 0.0) && RealIs(AwakeFixedId, FixedStep) &&
               RealIs(AwakeUiId, 0.0) && RealIs(AwakeGameId, 0.0) && IntIs(AwakeFrameId, 0);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

} // namespace

// 첫 Tick 전(Awake)과 Tick 두 번의 값: Delta·UiDelta는 그 프레임 delta, GameSeconds는 누적,
// Frame은 1부터다.
TEST(ScriptTime_ReadsWorldClock) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Keeper() != ObjectHandle{});
    CHECK(fixture.AwakeReadZero());

    REQUIRE(fixture.Tick());
    CHECK(fixture.TickRead(RealDelta, RealDelta, RealDelta, 1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.TickRead(RealDelta, RealDelta, RealDelta + RealDelta, 2));
    CHECK(logs.Warnings() == 0);
}

// 배율은 Delta·GameSeconds에만 들고 UiDelta에는 들지 않는다. pause한 프레임은 Frame만 늘리고
// GameSeconds에 더하지 않는다(그 프레임에는 Tick hook이 없다).
TEST(ScriptTime_ScaleAndPause) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.world->Clock().SetTimeScale(DoubledScale));
    REQUIRE(fixture.Tick());
    const double scaled = RealDelta * DoubledScale;
    CHECK(fixture.TickRead(scaled, RealDelta, scaled, 1));

    fixture.world->SetPaused(true);
    REQUIRE(fixture.Tick());
    CHECK(fixture.IntIs(FrameId, 1)); // pause 중에는 Tick hook이 없다

    fixture.world->SetPaused(false);
    REQUIRE(fixture.Tick());
    CHECK(fixture.TickRead(scaled, RealDelta, scaled + scaled, 3));
    CHECK(logs.Warnings() == 0);
}

// travel한 새 World는 자기 시계로 0부터 센다(같은 runtime — 묶음 그대로).
TEST(ScriptTime_TravelStartsNewClock) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Travel(2));
    CHECK(fixture.AwakeReadZero());
    REQUIRE(fixture.Tick());
    CHECK(fixture.TickRead(RealDelta, RealDelta, RealDelta, 1));
    CHECK(logs.Warnings() == 0);
}

// `Time.SetDilation`은 배율을 바꾸고 적용한 배율을 돌려준다. 바꾼 배율은 다음 프레임 Delta에
// 보이고 `Time.Dilation`이 읽는다(w6-D1·D4).
TEST(ScriptTime_SetDilationScalesNextFrame) {
    Logs logs;
    Fixture fixture(DilationProgram, DilationManifest, DilationPackage);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Keeper() != ObjectHandle{});

    REQUIRE(fixture.Tick());
    CHECK(fixture.RealIs(PacerDeltaId, RealDelta));
    CHECK(fixture.RealIs(SeenId, 1.0));
    CHECK(fixture.RealIs(AppliedId, HalfScale));
    CHECK(fixture.RealIs(AfterId, HalfScale));
    CHECK(fixture.world->Clock().TimeScale() == HalfScale);

    REQUIRE(fixture.Tick());
    CHECK(fixture.RealIs(PacerDeltaId, RealDelta * HalfScale));
    CHECK(fixture.RealIs(SeenId, HalfScale));
    CHECK(fixture.RealIs(AppliedId, HalfScale));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 범위 밖 요청은 WorldSettings 범위(기본 [0.0001, 20])로 잘리고 Warning을 남긴다(UE
// SetGlobalTimeDilation과 같다). 돌려준 값은 적용한 배율이다.
TEST(ScriptTime_SetDilationClampsWithWarning) {
    Logs logs;
    Fixture fixture(DilationProgram, DilationManifest, DilationPackage);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.WriteReal(RequestedId, TooFast));
    REQUIRE(fixture.Tick());
    CHECK(fixture.RealIs(AppliedId, DefaultMaxGlobalTimeDilation));
    CHECK(fixture.RealIs(AfterId, DefaultMaxGlobalTimeDilation));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Contains("Time.SetDilation clamped 5000 to 20 (WorldSettings range [0.0001, 20], "
                        "clock limit 1000)"));

    REQUIRE(fixture.WriteReal(RequestedId, 0.0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.RealIs(PacerDeltaId, RealDelta * DefaultMaxGlobalTimeDilation));
    CHECK(fixture.RealIs(AppliedId, DefaultMinGlobalTimeDilation));
    CHECK(fixture.world->Clock().TimeScale() == DefaultMinGlobalTimeDilation);
    CHECK(logs.Warnings() == 2);
    CHECK(logs.Contains("Time.SetDilation clamped 0 to 0.0001 (WorldSettings range [0.0001, 20], "
                        "clock limit 1000)"));
    CHECK(logs.Errors() == 0);
}

// 서술자가 표와 다르면 묶지 않는다(수신자를 싣는 앞 내리기 `zb1>f64`, 종류가 다른 `>f64` Frame).
TEST(ScriptTime_RefusesOtherDescriptor) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    ScriptRuntime* runtime = fixture.session.Runtime();
    REQUIRE(runtime != nullptr);
    struct Case {
        StringView name;
        StringView descriptor;
        StringView expected;
    };
    const Case cases[] = {
        {"Time.Delta", "zb1>f64",
         "'Time.Delta': descriptor 'zb1>f64' does not match the host signature '>f64'"},
        {"Time.Frame", ">f64",
         "'Time.Frame': descriptor '>f64' does not match the host signature '>i64'"},
        {"Time.Dilation", "f64>f64",
         "'Time.Dilation': descriptor 'f64>f64' does not match the host signature '>f64'"},
        {"Time.SetDilation", ">f64",
         "'Time.SetDilation': descriptor '>f64' does not match the host signature 'f64>f64'"},
    };
    for (const Case& item : cases) {
        StringBuilder<256> why(fixture.allocator);
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::LanguageFunction;
        request.name = item.name;
        request.descriptor = item.descriptor;
        auto bound = runtime->Host().Bind(request, why);
        CHECK(!bound && bound.Error() == ErrorCode::InvalidArgument);
        CHECK(why.View() == item.expected);
    }

    CHECK(logs.Warnings() == 0);
}

} // namespace script_world_time_tests_file
