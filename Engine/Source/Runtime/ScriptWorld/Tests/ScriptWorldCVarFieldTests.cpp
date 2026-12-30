#include <Config/CVar.h>
#include <Config/Tests/ConfigTestSupport.h>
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
#include <World/World.h>
#include <stdio.h>

// 스크립트 정의 CVar 시험이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25.9절 d4-D3·D4): session이
// 링크 전에 `@cvar` 필드를 설정 문맥에 등록하고(같은 이름·같은 종류는 그 변수를 쓰고, 다른
// 종류·설정 문맥 없음은 묶지 않는다), WorldService의 `@cvar` 필드는 Awake 전과 바뀐 Sync마다 World
// 범위 값의 거울이 된다(값이 바뀐 필드만 `Changed`, 같은 Sync의 `on CVars.Changed()`는 새 값을
// 읽는다).
namespace script_world_cvar_field_test {

using namespace rocks;

// `@cvar("game.keeper.rate")`와 같은 이름·같은 종류(double)의 C++ 변수다(재사용 시험).
constinit CVar<double> SharedRate =
    cvar::Var("game.keeper.rate", 2.0).Help("Keeper speed from C++");

// 같은 이름·다른 종류(int32)의 C++ 변수다(거부 시험).
constinit CVar<int32> ClashingRate = cvar::Var("game.keeper.rate", 2).Help("Keeper speed as int");

} // namespace script_world_cvar_field_test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_cvar_field_tests_file {

namespace {

using namespace script_world_cvar_field_test;

constexpr double Frame = 1.0 / 60.0;
constexpr double DefaultRate = 1.5;
constexpr double CodeRate = 3.5;
constexpr double ScopedRate = 4.0;
constexpr double TravelRate = 6.5;
constexpr int64 DefaultCount = 4;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

// Keeper의 Awake는 거울이 쓴 값을 읽는다. Warden은 기반의 `@cvar` 필드도 거울로 받는다.
constexpr StringView Program = R"(open class Keeper : WorldService {
    @cvar("game.keeper.rate", Help: "Keeper speed", Min: 0, Max: 10) var Rate = 1.5;
    @cvar("game.keeper.title", Help: "Keeper title") var Title = "plain";
    var AwakeRate: float = 0.0;
    var AwakeTitle: string = "";
    var RateChanges: int = 0;
    var Heard: int = 0;
    var HeardRate: float = 0.0;

    on Awake() {
        AwakeRate = Rate;
        AwakeTitle = Title;
    }

    on Rate.Changed() {
        RateChanges = RateChanges + 1;
    }

    on CVars.Changed() {
        Heard = Heard + 1;
        HeardRate = Rate;
    }
}

class Warden : Keeper {
    @cvar("game.warden.count", Help: "Warden count", Min: 1) var Count: int = 4;
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Rate", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Title", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeRate", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.AwakeTitle", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.RateChanges", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.Heard", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Keeper.HeardRate", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Warden", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Warden.Count", "id": "00000000000000000000000000000e21", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Warden"] })";

// 모듈 목록 변경(29장 32.29절)에서 더하는 `@cvar` 모듈이다.
constexpr StringView LanternProgram = R"(class Lantern : WorldService {
    @cvar("game.lantern.level", Help: "Lantern level", Min: 0) var Level: int = 3;
}
)";

constexpr StringView LanternManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lantern.Lantern", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lantern.Lantern.Level", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false }
] })json";

// 같은 이름의 `@cvar`를 다른 종류(string)로 선언한 모듈이다(거부 시험).
constexpr StringView ClashProgram = R"(class Clash : WorldService {
    @cvar("game.keeper.rate", Help: "Rate as text") var Rate = "fast";
}
)";

constexpr StringView ClashManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Clash.Clash", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clash.Clash.Rate", "id": "00000000000000000000000000000e41", "aliases": [], "retired": false }
] })json";

constexpr Guid RateId{0, 0xe11};
constexpr Guid TitleId{0, 0xe12};
constexpr Guid AwakeRateId{0, 0xe13};
constexpr Guid AwakeTitleId{0, 0xe14};
constexpr Guid RateChangesId{0, 0xe15};
constexpr Guid HeardId{0, 0xe16};
constexpr Guid HeardRateId{0, 0xe17};
constexpr Guid CountId{0, 0xe21};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 미리 등록하는 같은 이름의 C++ 변수다.
enum class Preset : uint8 {
    None,
    SameType,
    OtherType
};

// 설정 문맥·타입·컴파일·session 한 벌이다. 소멸은 Shutdown(CVar 범위 파괴) → EndWorld → World 소멸
// → session → 타입 → 설정 문맥 순이다(설정 문맥이 첫 멤버라 가장 늦게 없어진다).
struct Fixture {
    explicit Fixture(Preset preset = Preset::None) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare(preset);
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

    bool Prepare(Preset preset) noexcept {
        if (preset == Preset::SameType && !Settings().Register(SharedRate)) {
            return FailWith("settings", "register shared");
        }

        if (preset == Preset::OtherType && !Settings().Register(ClashingRate)) {
            return FailWith("settings", "register clashing");
        }

        if (!Settings().Sync()) {
            return FailWith("settings", "sync");
        }

        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    config::ConfigContext& Settings() noexcept {
        return config.Context();
    }

    // World 하나를 만든다(settings는 그 World가 빌리는 설정 문맥 — null이면 없음).
    UniquePtr<World> Make(uint64 context, config::ConfigContext* settings) noexcept {
        WorldDesc desc;
        desc.name = "Keepers";
        desc.context = {0x43564644ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        desc.settings = settings;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    // 설정 문맥이 있는 World를 만들어 시작한다.
    bool Start(uint64 context) noexcept {
        world = Make(context, &Settings());
        if (!world) {
            return FailWith("world", "make");
        }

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

    ObjectHandle Warden() noexcept {
        ScriptWorldSubsystem* subsystem = world->GetSubsystem<ScriptWorldSubsystem>();
        return subsystem != nullptr && subsystem->ServiceCount() == 1 ? subsystem->Service(0)
                                                                      : ObjectHandle{};
    }

    // 값 층 입력 하나를 넣고 Sync한다.
    bool Assign(StringView name, StringView value) noexcept {
        if (!Settings().AddAssignment(config::ConfigLayer::Code, "test", name, value)) {
            return FailWith("assign", name);
        }

        return Settings().Sync() ? true : FailWith("sync", name);
    }

    Result<FieldValue> Read(Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), Warden(),
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    bool RealIs(Guid id, double expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value().float64 != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %g", read.Value().float64);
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

    bool TextIs(Guid id, StringView expected) noexcept {
        auto read = Read(id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return read.Value().string.View() == expected
                   ? true
                   : FailWith("text", read.Value().string.View());
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk() ? true : FailWith("tick", "failed");
    }

    // modules 프로그램을 요청하고 한 프레임 돌린다(프레임 끝에 적용된다).
    bool Reload(Span<const sparks::BytecodeModule* const> program) noexcept {
        if (!session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) {
            return FailWith("reload", "request");
        }

        return Tick();
    }

    // Rate의 `Changed` 수, `CVars.Changed` 수와 그때 읽은 Rate가 expected다.
    bool HeardIs(int64 rateChanges, int64 heard, double heardRate) noexcept {
        return IntIs(RateChangesId, rateChanges) && IntIs(HeardId, heard) &&
               RealIs(HeardRateId, heardRate);
    }

    rocks::test::config::ConfigFixture config;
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

// 등록·Awake: 링크 전에 `@cvar` 변수가 생기고(범위는 Min·Max), 등록 전에 들어온 값 입력은 등록 때
// 넘어온다. Awake는 기본값과 넘어온 값을 거울 필드로 읽는다(파생 service는 기반 필드도 받는다).
TEST(ScriptCVarField_AwakeSeesValues) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Settings().AddAssignment(config::ConfigLayer::Code, "early",
                                             "game.keeper.title", "early"));
    REQUIRE(fixture.Settings().Sync()); // 등록 전 이름이라 대기 값으로 남는다
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Warden() != ObjectHandle{});
    CHECK(fixture.Settings().FindVariable("game.keeper.rate").IsOk());
    CHECK(fixture.Settings().FindVariable("game.warden.count").IsOk());
    CHECK(fixture.RealIs(AwakeRateId, DefaultRate));
    CHECK(fixture.TextIs(AwakeTitleId, "early"));
    CHECK(fixture.IntIs(CountId, DefaultCount));
    // 범위 밖 값(Max 10)과 Min 아래 값은 Config가 받지 않는다.
    CHECK(!fixture.Settings().AddAssignment(config::ConfigLayer::Code, "test", "game.keeper.rate",
                                            "11"));
    CHECK(!fixture.Settings().AddAssignment(config::ConfigLayer::Code, "test", "game.warden.count",
                                            "0"));
    CHECK(logs.Warnings() == 0);
}

// Sync 거울: 바뀐 Sync는 그 안에서 필드를 쓰고(값이 바뀐 필드만 `Changed`), 같은 Sync의
// `on CVars.Changed()`는 새 값을 읽는다. 바뀌지 않은 Sync는 아무것도 쓰지 않는다.
TEST(ScriptCVarField_SyncMirrorsFields) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(0, 0, 0.0));

    REQUIRE(fixture.Assign("game.keeper.rate", "3.5"));
    CHECK(fixture.RealIs(RateId, CodeRate));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(1, 1, CodeRate));

    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(1, 1, CodeRate));

    // Title만 바뀐 Sync: Rate의 `Changed`는 없다.
    REQUIRE(fixture.Assign("game.keeper.title", "late"));
    CHECK(fixture.TextIs(TitleId, "late"));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(1, 2, CodeRate));
    REQUIRE(fixture.Assign("game.warden.count", "6"));
    CHECK(fixture.IntIs(CountId, 6));
    CHECK(logs.Warnings() == 0);
}

// 같은 이름·같은 종류의 C++ 변수가 있으면 그 변수를 쓴다(기본값은 C++ 변수의 것). 그 변수의 World
// 범위 값도 거울로 온다.
TEST(ScriptCVarField_SharesVariableOfSameType) {
    Logs logs;
    Fixture fixture(Preset::SameType);
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    CHECK(fixture.RealIs(AwakeRateId, SharedRate.Get()));
    REQUIRE(SharedRate.Set(ScopedRate, {.scope = fixture.world->CVarScope()}));
    REQUIRE(fixture.Settings().Sync());
    CHECK(fixture.RealIs(RateId, ScopedRate));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(1, 1, ScopedRate));
    CHECK(logs.Warnings() == 0);
}

// 같은 이름·다른 종류의 변수가 있으면 모듈을 묶지 않는다(원인 로그 — World 초기화 실패).
TEST(ScriptCVarField_RefusesOtherType) {
    Logs logs;
    Fixture fixture(Preset::OtherType);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, &fixture.Settings());
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(logs.Contains(
        "@cvar field 'Keeper.Rate' could not register CVar 'game.keeper.rate': TypeMismatch"));
}

// 설정 문맥이 없는 World는 `@cvar`가 있는 모듈을 묶지 않는다.
TEST(ScriptCVarField_NoSettingsRefusesLink) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, nullptr);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(logs.Contains("the World has no settings context"));
}

// travel 뒤 새 World의 service가 지금 값을 받고 그 뒤 바뀜도 받는다(같은 runtime — 변수는 다시
// 등록해 같은 번호를 쓴다).
TEST(ScriptCVarField_TravelMirrorsNewWorld) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.Assign("game.keeper.rate", "3.5"));
    REQUIRE(fixture.Travel(2));
    CHECK(fixture.RealIs(AwakeRateId, CodeRate));
    REQUIRE(fixture.Assign("game.keeper.rate", "6.5"));
    CHECK(fixture.RealIs(RateId, TravelRate));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(1, 1, TravelRate));
    CHECK(logs.Warnings() == 0);
}

// 모듈 목록 변경과 `@cvar`(29장 32.29절): 더한 모듈의 변수는 링크 전에 등록되고, 바뀐 모듈(새
// bytecode)의 거울은 새 bytecode를 가리켜 Sync 거울·travel 재등록이 이어진다. 같은 이름·다른
// 종류의 변수를 선언한 추가는 거부다(이전 목록).
TEST(ScriptCVarField_ReloadModuleList) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    Compiled lantern(fixture.allocator);
    Compiled clash(fixture.allocator);
    Compiled again(fixture.allocator);
    const sparks::BytecodeModule* const lanternModule =
        lantern.Build(fixture.schema.View(), LanternProgram, "Lantern.spark", LanternManifest);
    const sparks::BytecodeModule* const clashModule =
        clash.Build(fixture.schema.View(), ClashProgram, "Clash.spark", ClashManifest);
    const sparks::BytecodeModule* const rebuilt =
        again.Build(fixture.schema.View(), Program, "Main.spark", Manifest, Package);
    REQUIRE(lanternModule != nullptr && clashModule != nullptr && rebuilt != nullptr);
    REQUIRE(fixture.Start(1));
    CHECK(!fixture.Settings().FindVariable("game.lantern.level").IsOk());

    const sparks::BytecodeModule* const withLantern[] = {fixture.module, lanternModule};
    REQUIRE(fixture.Reload(withLantern));
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.addedModules == 1);
    CHECK(fixture.Settings().FindVariable("game.lantern.level").IsOk());

    const sparks::BytecodeModule* const withClash[] = {fixture.module, lanternModule, clashModule};
    REQUIRE(fixture.Reload(withClash));
    CHECK(fixture.session.LastReload().error == ErrorCode::TypeMismatch);
    CHECK(fixture.session.ModuleCount() == 2);

    // Main을 새 bytecode로 바꾸고 Lantern을 지운다 — 거울은 새 bytecode로 이어진다.
    const sparks::BytecodeModule* const rebuiltOnly[] = {rebuilt};
    REQUIRE(fixture.Reload(rebuiltOnly));
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.LastReload().report.removedModules == 1);
    CHECK(fixture.session.ModuleCount() == 1);
    REQUIRE(fixture.Assign("game.keeper.rate", "3.5"));
    CHECK(fixture.RealIs(RateId, CodeRate));

    // travel 사이의 요청은 다시 묶을 때 설정 World와 함께 적용한다(Lantern 다시 더하기).
    const sparks::BytecodeModule* const rebuiltLantern[] = {rebuilt, lanternModule};
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world, ScriptWorldEnd::Travel));
    fixture.world.Reset();
    REQUIRE(fixture.session.RequestReload(rebuiltLantern, sparks::VmReloadExecutions::Cancel));
    REQUIRE(fixture.Start(2));
    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.session.ModuleCount() == 2);
    CHECK(fixture.RealIs(AwakeRateId, CodeRate));
    REQUIRE(fixture.Assign("game.keeper.rate", "6.5"));
    CHECK(fixture.RealIs(RateId, TravelRate));
    CHECK(logs.Contains("could not register CVar 'game.keeper.rate': TypeMismatch"));
}

} // namespace script_world_cvar_field_tests_file
