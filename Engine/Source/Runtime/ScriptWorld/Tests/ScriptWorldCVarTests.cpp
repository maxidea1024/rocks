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
#include <SparksVm/VmHost.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// 내장 CVar 지원 시험이다(Docs/Design/ScriptRuntime/21-EI5d.ko.md 25절 d-D2–D7): 리터럴
// `CVar("x")`는 이름·칸 종류를 링크 때 확인하고(모르는 이름·종류 다름·이름 지정 인자·설정 문맥 없음
// 거부), `CVarRef<T>.Value`는 게임 lane snapshot의 World 범위 값을 읽으며(Sync 전 그대로·뒤 새 값),
// `CVars.Find<T>`는 없는 이름·종류 다름을 null로 돌려준다. travel 뒤에는 새 World의 범위를 읽는다.
// `on CVars.Changed()`(25.6절 d3-D4·D5)는 World에서 보이는 값이 바뀐 Sync 뒤 첫 스크립트 단계에 한
// 번씩 받는다.
namespace script_world_cvar_test {

using namespace rocks;

constinit CVar<bool> ScriptFlag = cvar::Var("game.script.flag", false).Help("Script flag");

constinit CVar<int32> ScriptCount = cvar::Var("game.script.count", 3).Help("Script count");

constinit CVar<int64> ScriptSeed =
    cvar::Var("game.script.seed", int64(1) << 40).Help("Script seed");

constinit CVar<double> ScriptSpeed = cvar::Var("game.script.speed", 1.5).Help("Script speed");

constinit CVar<float> ScriptScale = cvar::Var("game.script.scale", 0.25f).Help("Script scale");

constinit CVar<String> ScriptTitle = cvar::Var("game.script.title", "plain").Help("Script title");

constinit CVar<Name> ScriptMap = cvar::Var<Name>("game.script.map", "Lobby").Help("Script map");

} // namespace script_world_cvar_test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_cvar_tests_file {

namespace {

using namespace script_world_cvar_test;

constexpr double Frame = 1.0 / 60.0;

constexpr int64 GlobalCount = 5;
constexpr int64 ScopedCount = 7;
constexpr int64 TravelCount = 9;
constexpr int64 ScopedSeed = -5;
constexpr double ScopedSpeed = 2.5;
constexpr float ScopedScale = 0.5f;
constexpr int64 MaskedCount = 11;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Reader는 Awake에서 여섯 CVar 값을 읽고 지역 리터럴이 같은 변수를 읽는지 본다(CVarRef는 `==`가
// 없다). Finder는 이름으로 찾는다(있음·없는
// 이름·종류 다름).
constexpr StringView Program = R"(class Reader : Actor {
    var Flag: CVarRef<bool> = CVar("game.script.flag");
    var Count: CVarRef<int> = CVar("game.script.count");
    var Seed: CVarRef<int> = CVar("game.script.seed");
    var Speed: CVarRef<float> = CVar("game.script.speed");
    var Scale: CVarRef<float> = CVar("game.script.scale");
    var Title: CVarRef<string> = CVar("game.script.title");
    var FlagValue = false;
    var CountValue: int = 0;
    var SeedValue: int = 0;
    var SpeedValue: float = 0.0;
    var ScaleValue: float = 0.0;
    var TitleValue: string = "";
    var Same = false;

    on Awake() {
        FlagValue = Flag.Value;
        CountValue = Count.Value;
        SeedValue = Seed.Value;
        SpeedValue = Speed.Value;
        ScaleValue = Scale.Value;
        TitleValue = Title.Value;
        let again: CVarRef<int> = CVar("game.script.count");
        Same = again.Value == Count.Value;
    }
}

class Finder : Actor {
    var Found = false;
    var FoundValue: int = 0;
    var Missing = false;
    var WrongType = false;

    on Awake() {
        if (let count = CVars.Find<int>("game.script.count")) {
            Found = true;
            FoundValue = count.Value;
        }
        Missing = CVars.Find<int>("game.script.none") == null;
        WrongType = CVars.Find<string>("game.script.count") == null;
    }
}

class Listener : Actor {
    var Count: CVarRef<int> = CVar("game.script.count");
    var Changes: int = 0;
    var Seen: int = 0;

    on CVars.Changed() {
        Changes = Changes + 1;
        Seen = Count.Value;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Reader", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Flag", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Count", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Seed", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Speed", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Scale", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Title", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.FlagValue", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.CountValue", "id": "00000000000000000000000000000d18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.SeedValue", "id": "00000000000000000000000000000d19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.SpeedValue", "id": "00000000000000000000000000000d1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.ScaleValue", "id": "00000000000000000000000000000d1b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.TitleValue", "id": "00000000000000000000000000000d1c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Same", "id": "00000000000000000000000000000d1d", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Finder", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Found", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.FoundValue", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Missing", "id": "00000000000000000000000000000d23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.WrongType", "id": "00000000000000000000000000000d24", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Count", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Changes", "id": "00000000000000000000000000000d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Seen", "id": "00000000000000000000000000000d33", "aliases": [], "retired": false }
] })json";

constexpr TypeId ReaderType{0, 0xd01};
constexpr Guid ReaderFlagValueId{0, 0xd17};
constexpr Guid ReaderCountValueId{0, 0xd18};
constexpr Guid ReaderSeedValueId{0, 0xd19};
constexpr Guid ReaderSpeedValueId{0, 0xd1a};
constexpr Guid ReaderScaleValueId{0, 0xd1b};
constexpr Guid ReaderTitleValueId{0, 0xd1c};
constexpr Guid ReaderSameId{0, 0xd1d};
constexpr TypeId FinderType{0, 0xd02};
constexpr Guid FinderFoundId{0, 0xd21};
constexpr Guid FinderFoundValueId{0, 0xd22};
constexpr Guid FinderMissingId{0, 0xd23};
constexpr Guid FinderWrongTypeId{0, 0xd24};
constexpr TypeId ListenerType{0, 0xd03};
constexpr Guid ListenerChangesId{0, 0xd32};
constexpr Guid ListenerSeenId{0, 0xd33};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// Reader가 읽은 값 한 벌이다.
struct Seen {
    bool flag;
    int64 count;
    int64 seed;
    double speed;
    double scale;
    StringView title;
};

constexpr Seen GlobalSeen{false, 3, int64(1) << 40, 1.5, 0.25, "plain"};

// 설정 문맥·타입·컴파일·session 한 벌이다. 소멸은 Shutdown(CVar 범위 파괴) → EndWorld → World 소멸
// → session → 타입 → 설정 문맥 순이다(설정 문맥이 첫 멤버라 가장 늦게 없어진다).
struct Fixture {
    // marked가 있으면 그 필드에 노출 attribute를 붙여 bytecode를 바꾼 뒤 더한다(host 거부 확인).
    explicit Fixture(StringView marked = StringView(), uint32 attributes = 0) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
        prepared = Prepare(marked, attributes);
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

    bool Prepare(StringView marked, uint32 attributes) noexcept {
        if (!Settings().Register(ScriptFlag, ScriptCount, ScriptSeed, ScriptSpeed, ScriptScale,
                                 ScriptTitle, ScriptMap) ||
            !Settings().Sync()) {
            return FailWith("settings", "register");
        }

        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!marked.IsEmpty()) {
            bool found = false;
            for (sparks::BytecodeTypeField& field :
                 const_cast<sparks::BytecodeModule*>(module)->classFields) {
                if (module->String(field.name) == marked) {
                    field.attributes |= attributes;
                    found = true;
                }
            }

            if (!found) {
                return FailWith("mark", marked);
            }
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    config::ConfigContext& Settings() noexcept {
        return config.Context();
    }

    // World 하나를 만든다(settings는 그 World가 빌리는 설정 문맥 — null이면 없음).
    UniquePtr<World> Make(uint64 context, config::ConfigContext* settings) noexcept {
        WorldDesc desc;
        desc.name = "Configured";
        desc.context = {0x43564152ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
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

    // 이 World 범위에 값 한 벌을 쓴다(Sync는 호출부가 한다).
    bool SetScoped(int64 count) noexcept {
        const cvar::SetOptions options{.scope = world->CVarScope()};
        return ScriptFlag.Set(true, options) && ScriptCount.Set(int32(count), options) &&
               ScriptSeed.Set(ScopedSeed, options) && ScriptSpeed.Set(ScopedSpeed, options) &&
               ScriptScale.Set(ScopedScale, options) && ScriptTitle.Set("scoped", options);
    }

    Result<FieldValue> Read(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return Result<FieldValue>::Failure(read.Error());
        }

        return Result<FieldValue>::Success(Move(value));
    }

    bool RealIs(ObjectHandle object, Guid id, double expected) noexcept {
        auto read = Read(object, id);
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

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        auto read = Read(object, id);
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

    bool BoolIs(ObjectHandle object, Guid id, bool expected) noexcept {
        auto read = Read(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return read.Value().boolean == expected ? true : FailWith("bool", "differs");
    }

    bool TextIs(ObjectHandle object, Guid id, StringView expected) noexcept {
        auto read = Read(object, id);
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

    // listener가 받은 `CVars.Changed` 수와 마지막에 읽은 Count 값이 expected다.
    bool HeardIs(ObjectHandle listener, int64 changes, int64 seen) noexcept {
        return IntIs(listener, ListenerChangesId, changes) && IntIs(listener, ListenerSeenId, seen);
    }

    // 새 Reader 하나가 Awake에서 읽은 값이 expected다.
    bool ReaderSees(const Seen& expected) noexcept {
        auto reader = world->SpawnActor(ReaderType);
        if (!reader) {
            return FailWith("spawn", ErrorCodeName(reader.Error()));
        }

        const ObjectHandle object = reader.Value();
        return BoolIs(object, ReaderFlagValueId, expected.flag) &&
               IntIs(object, ReaderCountValueId, expected.count) &&
               IntIs(object, ReaderSeedValueId, expected.seed) &&
               RealIs(object, ReaderSpeedValueId, expected.speed) &&
               RealIs(object, ReaderScaleValueId, expected.scale) &&
               TextIs(object, ReaderTitleValueId, expected.title) &&
               BoolIs(object, ReaderSameId, true);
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

// runtime host에 CVar 리터럴 묶기를 직접 청한다(링크 거부 사유 확인).
Result<sparks::VmHostBinding> BindLiteral(ScriptRuntime& runtime, StringView type, StringView text,
                                          StringView namedArguments,
                                          StringBuilderBase& reason) noexcept {
    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Literal;
    request.name = type;
    request.literal = text;
    request.namedArguments = namedArguments;
    return runtime.Host().Bind(request, reason);
}

// runtime host에 언어 함수 묶기를 직접 청한다.
Result<sparks::VmHostBinding> BindFunction(ScriptRuntime& runtime, StringView name,
                                           StringView descriptor,
                                           StringBuilderBase& reason) noexcept {
    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::LanguageFunction;
    request.name = name;
    request.descriptor = descriptor;
    return runtime.Host().Bind(request, reason);
}

bool Mentions(StringView text, StringView fragment) noexcept {
    return text.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound
               ? true
               : FailWith("reason", text);
}

} // namespace

// Value: Global 값, World 범위 값(Sync 전 그대로·뒤 새 값)을 네 타입(bool·int·float·string —
// int32·int64·float32·float64 칸)으로 읽는다. 같은 이름 리터럴은 같은 변수를 읽는다.
TEST(ScriptCVar_ValueReadsWorldScope) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    CHECK(fixture.ReaderSees(GlobalSeen));

    REQUIRE(ScriptCount.Set(int32(GlobalCount)));
    REQUIRE(fixture.Settings().Sync());
    Seen global = GlobalSeen;
    global.count = GlobalCount;
    CHECK(fixture.ReaderSees(global));

    REQUIRE(fixture.SetScoped(ScopedCount));
    CHECK(fixture.ReaderSees(global));
    REQUIRE(fixture.Settings().Sync());
    const Seen scoped{true, ScopedCount, ScopedSeed, ScopedSpeed, ScopedScale, "scoped"};
    CHECK(fixture.ReaderSees(scoped));
    CHECK(logs.Warnings() == 0);
}

// `CVars.Find<T>`: 있는 이름은 그 참조, 없는 이름·종류가 다른 변수는 null이다. 묶기는 서술자
// `s>?<x>`와 읽히는 타입 인자만 받는다. `CVarRef.Value`는 네 서술자만 묶는다.
TEST(ScriptCVar_FindByName) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    auto finder = fixture.world->SpawnActor(FinderType);
    REQUIRE(finder);
    CHECK(fixture.BoolIs(finder.Value(), FinderFoundId, true));
    CHECK(fixture.IntIs(finder.Value(), FinderFoundValueId, GlobalSeen.count));
    CHECK(fixture.BoolIs(finder.Value(), FinderMissingId, true));
    CHECK(fixture.BoolIs(finder.Value(), FinderWrongTypeId, true));

    ScriptRuntime& runtime = *fixture.session.Runtime();
    StringBuilder<256> reason(fixture.allocator);
    CHECK(!BindFunction(runtime, "CVars.Find<int>", "s>x", reason));
    CHECK(Mentions(reason.View(), "does not match the host signature 's>?<x>'"));
    reason.Clear();
    CHECK(!BindFunction(runtime, "CVars.Find<Vector>", "s>?<x>", reason));
    CHECK(Mentions(reason.View(), "CVars.Find<Vector> is not readable from Sparks"));
    reason.Clear();
    CHECK(BindFunction(runtime, "CVars.Find<string>", "s>?<x>", reason).IsOk());
    reason.Clear();
    CHECK(!BindFunction(runtime, "CVarRef.Value", "x>v3", reason));
    CHECK(Mentions(reason.View(), "is not a CVarRef<T>.Value signature"));
    reason.Clear();
    CHECK(BindFunction(runtime, "CVarRef.Value", "x>f64", reason).IsOk());
    CHECK(logs.Warnings() == 0);
}

// 리터럴 거부: 모르는 이름, 칸 종류가 T와 다름, Sparks 타입이 없는 칸(Name), 읽히지 않는 타입
// 인자, 이름 지정 인자.
TEST(ScriptCVar_LiteralRefusals) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    ScriptRuntime& runtime = *fixture.session.Runtime();
    StringBuilder<256> reason(fixture.allocator);
    CHECK(BindLiteral(runtime, "CVarRef<int>", "game.script.count", "", reason).IsOk());
    reason.Clear();
    CHECK(!BindLiteral(runtime, "CVarRef<int>", "game.script.none", "", reason));
    CHECK(Mentions(reason.View(), "unknown CVar 'game.script.none'"));
    reason.Clear();
    CHECK(!BindLiteral(runtime, "CVarRef<string>", "game.script.count", "", reason));
    CHECK(Mentions(reason.View(), "CVar 'game.script.count' holds int32, not string"));
    reason.Clear();
    CHECK(!BindLiteral(runtime, "CVarRef<string>", "game.script.map", "", reason));
    CHECK(Mentions(reason.View(), "CVar 'game.script.map' holds a name"));
    reason.Clear();
    CHECK(!BindLiteral(runtime, "CVarRef<Vector>", "game.script.count", "", reason));
    CHECK(Mentions(reason.View(), "CVarRef<Vector> is not readable from Sparks"));
    reason.Clear();
    CHECK(!BindLiteral(runtime, "CVarRef<int>", "game.script.count", "Scope: 1", reason));
    CHECK(Mentions(reason.View(), "a CVar literal takes no named arguments"));
}

// 설정 문맥이 없는 World는 CVar 리터럴을 쓰는 모듈을 묶지 못한다(원인 로그 — World 초기화 실패).
TEST(ScriptCVar_NoSettingsRefusesLink) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1, nullptr);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(logs.Contains("the World has no settings context"));
}

// travel 뒤 같은 runtime은 새 World의 범위를 읽는다(지난 World 범위 값은 남지 않는다).
TEST(ScriptCVar_TravelReadsNewWorldScope) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.SetScoped(ScopedCount));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world, ScriptWorldEnd::Travel));
    fixture.world.Reset();
    REQUIRE(fixture.Settings().Sync());

    REQUIRE(fixture.Start(2));
    CHECK(fixture.ReaderSees(GlobalSeen));
    REQUIRE(fixture.SetScoped(TravelCount));
    REQUIRE(fixture.Settings().Sync());
    const Seen scoped{true, TravelCount, ScopedSeed, ScopedSpeed, ScopedScale, "scoped"};
    CHECK(fixture.ReaderSees(scoped));
    CHECK(logs.Warnings() == 0);
}

// 노출 attribute(`@edit`·`@save`·`@net`)가 붙은 CVarRef 필드는 사유와 함께 거부한다(컴파일러가
// 먼저 거부하므로 bytecode attribute를 바꿔 host 검사를 본다).
TEST(ScriptCVar_ExposedFieldsAreRefused) {
    struct Case {
        StringView field;
        uint32 attributes;
    };
    const Case cases[] = {
        {"Speed", sparks::BytecodeFieldEdit},
        {"Title", sparks::BytecodeFieldSave},
        {"Count", sparks::BytecodeFieldNet},
    };
    for (const Case& item : cases) {
        Logs logs;
        Fixture fixture(item.field, item.attributes);
        REQUIRE(fixture.prepared);
        fixture.world = fixture.Make(1, &fixture.Settings());
        REQUIRE(fixture.world);
        CHECK(!fixture.world->Initialize());
        CHECK(
            logs.Contains("CVarRef fields stay in the script; save or edit the CVar name instead"));
    }
}

// `on CVars.Changed()`: 바뀐 것이 없는 Sync는 알리지 않고, Global 바뀜·World 범위 바뀜은 Sync 뒤 첫
// 스크립트 단계에 한 번(Sync마다) 준다. World 범위가 가린 Global 바뀜은 World에서 보이지 않는다.
// 묶음은 구독 instance마다 하나이고 파괴하면 빠진다.
TEST(ScriptCVar_ChangedAfterSync) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    auto spawned = fixture.world->SpawnActor(ListenerType);
    REQUIRE(spawned);
    const ObjectHandle listener = spawned.Value();
    CHECK(fixture.session.CVarChangedBindingCount() == 1);
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 0, 0));

    // Global 바뀜: Sync 뒤 첫 단계에서 새 값을 읽는다.
    REQUIRE(ScriptCount.Set(int32(GlobalCount)));
    REQUIRE(fixture.Settings().Sync());
    CHECK(fixture.HeardIs(listener, 0, 0));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 1, GlobalCount));
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 1, GlobalCount));

    // World 범위 바뀜.
    REQUIRE(fixture.SetScoped(ScopedCount));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 2, ScopedCount));

    // World 범위가 가린 Global 바뀜은 알리지 않고, 가리지 않은 변수(map)의 Global 바뀜은 알린다.
    REQUIRE(ScriptCount.Set(int32(MaskedCount)));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 2, ScopedCount));
    REQUIRE(ScriptMap.Set("Arena"));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 3, ScopedCount));

    // Sync마다 한 번이다.
    REQUIRE(ScriptMap.Set("Lobby"));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(ScriptMap.Set("Arena"));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(listener, 5, ScopedCount));

    // 묶음은 instance마다 하나이고 파괴하면 빠진다.
    auto other = fixture.world->SpawnActor(ListenerType);
    REQUIRE(other);
    CHECK(fixture.session.CVarChangedBindingCount() == 2);
    REQUIRE(fixture.world->DestroyActor(listener));
    REQUIRE(fixture.Tick());
    CHECK(fixture.session.CVarChangedBindingCount() == 1);
    REQUIRE(ScriptMap.Set("Lobby"));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(other.Value(), 1, ScopedCount));
    CHECK(logs.Warnings() == 0);
}

// travel 뒤에는 새 World의 범위를 관찰하고(지난 World의 묶음은 빠졌다), 묶기는 서술자 `x>void`만
// 받는다.
TEST(ScriptCVar_ChangedFollowsTravel) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start(1));
    REQUIRE(fixture.world->SpawnActor(ListenerType));
    CHECK(fixture.session.CVarChangedBindingCount() == 1);
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world, ScriptWorldEnd::Travel));
    fixture.world.Reset();
    CHECK(fixture.session.CVarChangedBindingCount() == 0);
    REQUIRE(fixture.Settings().Sync());

    REQUIRE(fixture.Start(2));
    REQUIRE(fixture.Settings().Sync());
    auto spawned = fixture.world->SpawnActor(ListenerType);
    REQUIRE(spawned);
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(spawned.Value(), 0, 0));
    REQUIRE(fixture.SetScoped(TravelCount));
    REQUIRE(fixture.Settings().Sync());
    REQUIRE(fixture.Tick());
    CHECK(fixture.HeardIs(spawned.Value(), 1, TravelCount));

    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Event;
    request.name = "CVars.Changed";
    request.descriptor = "x,i64>void";
    StringBuilder<256> reason(fixture.allocator);
    CHECK(!fixture.session.Runtime()->Host().Bind(request, reason));
    CHECK(Mentions(reason.View(), "does not match the CVars.Changed signature 'x>void'"));
    request.descriptor = "x>void";
    reason.Clear();
    CHECK(fixture.session.Runtime()->Host().Bind(request, reason).IsOk());
    CHECK(logs.Warnings() == 0);
}

} // namespace script_world_cvar_tests_file
