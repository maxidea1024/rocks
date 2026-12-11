#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <InputActions/InputActionData.h>
#include <InputActions/InputValue.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptInput/ScriptInputBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <SparksVm/VmHost.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <stdio.h>

// ScriptInput bridge 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5 — EI5c2b):
// session 확장이 넣은 `InputAction` 리터럴(사전 번호 host 값 — 같은 이름 같은 값, 다른 이름 다른
// 값, 모르는 이름·이름 지정 인자·사전 없음 거부)과 `InputAction.Value`(부른 instance의 플레이어 —
// PlayerController 자신의 Sparks component, 조종 Pawn의 Sparks component, 조종되지 않은 Pawn과
// World 서비스는 0 벡터), `InputAction?` 있음·없음, 다른 session install 거부를 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_input_bridge_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;
constexpr double Frame = 1.0 / 60.0;
// 읽기 전 표지 값이다(Tick이 덮어쓰면 0도 구별된다).
constexpr double Unread = 9.0;

constexpr StringView ActionSource = R"({ actions: [
  { name: "Jump", id: "6f1c0a3e9b2d4c58a7e1f0d2c3b4a596" },
  { name: "Fire", id: "0b9e3c1d2a4f4e6b8c7d5f1e2d3c4b5a" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true }
] })";

// Reader는 Tick마다 자기 플레이어의 Jump 값과(있으면) Fire 값을 읽는다. Awake는 리터럴 값 같음을
// 본다. Watcher는 World 서비스다(플레이어 없음).
constexpr StringView Program = R"(class Reader : ScriptableComponent {
    var Jump: InputAction = Action("Jump");
    var Fire: InputAction? = Action("Fire");
    var Spare: InputAction? = null;
    var X: float = 9.0;
    var Y: float = 9.0;
    var Z: float = 9.0;
    var FireX: float = 9.0;
    var SpareRead = false;
    var Same = false;
    var Differ = false;
    var Reads: int = 0;

    on Awake() {
        Same = Action("Jump") == Action("Jump") && Jump == Action("Jump");
        Differ = Action("Jump") != Action("Fire");
    }

    on Tick() {
        var value = Jump.Value;
        X = value.X;
        Y = value.Y;
        Z = value.Z;
        if (let held = Fire) {
            FireX = held.Value.X;
        }
        if (let other = Spare) {
            SpareRead = other.Value.X >= 0.0 || other.Value.X < 0.0;
        }
        Reads = Reads + 1;
    }
}

class Watcher : WorldService {
    var Jump: InputAction = Action("Jump");
    var X: float = 9.0;
    var Reads: int = 0;

    on Tick() {
        X = Jump.Value.X;
        Reads = Reads + 1;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Reader", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Jump", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Fire", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Spare", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.X", "id": "00000000000000000000000000000c14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Y", "id": "00000000000000000000000000000c15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Z", "id": "00000000000000000000000000000c16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.FireX", "id": "00000000000000000000000000000c17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.SpareRead", "id": "00000000000000000000000000000c18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Same", "id": "00000000000000000000000000000c19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Differ", "id": "00000000000000000000000000000c1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Reader.Reads", "id": "00000000000000000000000000000c1b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000c02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Jump", "id": "00000000000000000000000000000c21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.X", "id": "00000000000000000000000000000c22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Reads", "id": "00000000000000000000000000000c23", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Watcher"] })";

constexpr TypeId ReaderType{0, 0xc01};
constexpr Guid ReaderXId{0, 0xc14};
constexpr Guid ReaderYId{0, 0xc15};
constexpr Guid ReaderZId{0, 0xc16};
constexpr Guid ReaderFireXId{0, 0xc17};
constexpr Guid ReaderSpareReadId{0, 0xc18};
constexpr Guid ReaderSameId{0, 0xc19};
constexpr Guid ReaderDifferId{0, 0xc1a};
constexpr Guid ReaderReadsId{0, 0xc1b};
constexpr Guid WatcherXId{0, 0xc22};
constexpr Guid WatcherReadsId{0, 0xc23};

// 주입 값이다(Jump는 3축, Fire는 bool).
const Vec3d JumpValue(0.25, -0.5, 2.0);
const Vec3d FireValue(1.0, 0.0, 0.0);

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

bool BuildActions(Allocator& allocator, input::ActionNameDictionary& actions) noexcept {
    input::ActionNameDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(ActionSource, "Actions.json5") || !builder.TryBuild(actions, report)) {
        return FailWith("actions", report.View());
    }

    return true;
}

// 타입·사전·컴파일·session·bridge와 World 한 벌이다. withActions가 거짓이면 bridge에 사전을 주지
// 않는다. 소멸은 Shutdown → EndWorld → World 소멸 → session → bridge·사전 → 타입 순이다.
struct Fixture {
    explicit Fixture(bool withActions = true) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          actions(allocator), bridge(withActions ? &actions : nullptr), session(allocator),
          reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        Retire();
        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterGameplayTypes(modules) ||
            !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World, Gameplay and ScriptWorld types");
        }

        if (!BuildActions(allocator, actions)) {
            return false;
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddExtension(bridge.Extension())) {
            return FailWith("extension", "ScriptInput");
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    UniquePtr<World> Make(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Input";
        desc.context = {0x53494e50ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.kind = WorldKind::Game;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool Start() noexcept {
        world = Make(1);
        if (!world || !world->Initialize()) {
            return FailWith("world", "Initialize");
        }

        return world->BeginPlay() ? true : FailWith("world", "BeginPlay");
    }

    void Retire() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world).IsOk());
        }

        world.Reset();
    }

    bool Tick() noexcept {
        return world->Tick(Frame).IsOk();
    }

    // PlayerController 하나다(PlayerState·CameraDirector를 함께 만든다).
    ObjectHandle SpawnPlayer() noexcept {
        auto player = world->SpawnActor<PlayerController>();
        return player ? player.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnPawn() noexcept {
        auto pawn = world->SpawnActor<Pawn>();
        return pawn ? pawn.Value() : ObjectHandle{};
    }

    ObjectHandle AddReader(ObjectHandle actor) noexcept {
        auto reader = world->AddComponent(actor, ReaderType);
        return reader ? reader.Value() : ObjectHandle{};
    }

    Result<void> Possess(ObjectHandle controller, ObjectHandle pawn) noexcept {
        return world->With<Controller>(
            controller, [pawn](Controller& value) noexcept { return value.Possess(pawn); });
    }

    // player의 평가기에 Jump·Fire 연속 주입을 건다(평가마다 같은 값 — Tick 순서와 무관하다).
    bool Inject(ObjectHandle player) noexcept {
        struct Entry {
            StringView name;
            input::InputValueType type;
            Vec3d value;
        };
        const Entry entries[] = {{"Jump", input::InputValueType::Axis3D, JumpValue},
                                 {"Fire", input::InputValueType::Boolean, FireValue}};
        for (const Entry& entry : entries) {
            input::InputActionData action(allocator);
            action.id = actions.IdOf(actions.Find(entry.name));
            action.settings.valueType = entry.type;
            const input::InputValue value(entry.type, entry.value);
            auto injected =
                world->With<PlayerController>(player, [&](PlayerController& controller) noexcept {
                    return controller.ActionInput().StartContinuousInjection(action, value);
                });
            if (!injected) {
                return FailWith("inject", ErrorCodeName(injected.Error()));
            }
        }

        return true;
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

    // reader가 본 Jump 값이 expected다.
    bool JumpIs(ObjectHandle reader, const Vec3d& expected) noexcept {
        return RealIs(reader, ReaderXId, expected.x) && RealIs(reader, ReaderYId, expected.y) &&
               RealIs(reader, ReaderZId, expected.z);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    input::ActionNameDictionary actions;
    ScriptInputBridge bridge;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

// runtime host에 리터럴·언어 함수 묶기를 직접 청한다(링크 거부 사유 확인).
Result<sparks::VmHostBinding> BindLiteral(ScriptRuntime& runtime, StringView text,
                                          StringView namedArguments,
                                          StringBuilderBase& reason) noexcept {
    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Literal;
    request.name = "InputAction";
    request.literal = text;
    request.namedArguments = namedArguments;
    return runtime.Host().Bind(request, reason);
}

bool Mentions(StringView text, StringView fragment) noexcept {
    return text.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound
               ? true
               : FailWith("reason", text);
}

} // namespace

// 리터럴: 사전 번호 host 값이라 같은 이름은 같고 다른 이름은 다르다. 모르는 이름·이름 지정 인자는
// 링크 거부, `InputAction.Value`는 서술자 `x>v3`만 묶는다.
TEST(ScriptInput_ActionLiterals) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    CHECK(fixture.bridge.Session() == &fixture.session);
    const ObjectHandle pawn = fixture.SpawnPawn();
    REQUIRE(!pawn.IsNull());
    const ObjectHandle reader = fixture.AddReader(pawn);
    REQUIRE(!reader.IsNull());
    CHECK(fixture.BoolIs(reader, ReaderSameId, true));
    CHECK(fixture.BoolIs(reader, ReaderDifferId, true));

    ScriptRuntime& runtime = *fixture.session.Runtime();
    StringBuilder<256> reason(fixture.allocator);
    auto known = BindLiteral(runtime, "Fire", "", reason);
    CHECK(known.IsOk());
    reason.Clear();
    auto unknown = BindLiteral(runtime, "Crouch", "", reason);
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);
    CHECK(Mentions(reason.View(),
                   "unknown input action 'Crouch' (not in the action name dictionary)"));
    reason.Clear();
    auto named = BindLiteral(runtime, "Jump", "Count=si64", reason);
    REQUIRE(!named);
    CHECK(named.Error() == ErrorCode::InvalidArgument);
    CHECK(Mentions(reason.View(), "an input action literal takes no named arguments"));

    sparks::VmBindRequest value;
    value.kind = sparks::BytecodeRefKind::LanguageFunction;
    value.name = "InputAction.Value";
    value.descriptor = "x>v2";
    reason.Clear();
    auto wrong = runtime.Host().Bind(value, reason);
    REQUIRE(!wrong);
    CHECK(Mentions(reason.View(), "does not match the host signature 'x>v3'"));
    value.descriptor = "x>v3";
    reason.Clear();
    CHECK(runtime.Host().Bind(value, reason).IsOk());
}

// 사전 없는 bridge는 리터럴을 쓰는 모듈을 묶지 못한다(원인 로그 — World 초기화 실패).
TEST(ScriptInput_NoDictionaryRefusesLink) {
    Logs logs;
    Fixture fixture(false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(logs.Contains("no action name dictionary is given to the script input bridge"));
}

// Value: PlayerController 자신의 Sparks component와 조종 Pawn의 Sparks component는 그 플레이어의
// 값, 조종되지 않은 Pawn과 World 서비스는 0 벡터다. `InputAction?`은 있으면 읽고 없으면 건너뛴다.
TEST(ScriptInput_ValueFollowsPlayer) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    REQUIRE(!player.IsNull());
    const ObjectHandle controlled = fixture.SpawnPawn();
    const ObjectHandle idle = fixture.SpawnPawn();
    REQUIRE(!controlled.IsNull());
    REQUIRE(!idle.IsNull());
    REQUIRE(fixture.Possess(player, controlled));
    REQUIRE(fixture.Inject(player));
    const ObjectHandle onPlayer = fixture.AddReader(player);
    const ObjectHandle onPawn = fixture.AddReader(controlled);
    const ObjectHandle onIdle = fixture.AddReader(idle);
    REQUIRE(!onPlayer.IsNull());
    REQUIRE(!onPawn.IsNull());
    REQUIRE(!onIdle.IsNull());
    // Tick 전에는 표지 값이다(뒤의 0은 Tick이 쓴 값이다).
    CHECK(fixture.RealIs(onIdle, ReaderXId, Unread));
    // 첫 프레임은 평가 전에 읽을 수 있다(Tick 순서) — 둘째 프레임 값은 순서와 무관하다.
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());

    CHECK(fixture.JumpIs(onPlayer, JumpValue));
    CHECK(fixture.RealIs(onPlayer, ReaderFireXId, FireValue.x));
    CHECK(fixture.JumpIs(onPawn, JumpValue));
    CHECK(fixture.RealIs(onPawn, ReaderFireXId, FireValue.x));
    CHECK(fixture.JumpIs(onIdle, Vec3d()));
    CHECK(fixture.RealIs(onIdle, ReaderFireXId, 0.0));
    for (const ObjectHandle reader : {onPlayer, onPawn, onIdle}) {
        CHECK(fixture.IntIs(reader, ReaderReadsId, 2));
        CHECK(fixture.BoolIs(reader, ReaderSpareReadId, false));
    }

    ScriptWorldSubsystem* service = fixture.world->GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    REQUIRE(service->ServiceCount() == 1);
    const ObjectHandle watcher = service->Service(0);
    CHECK(fixture.IntIs(watcher, WatcherReadsId, 2));
    CHECK(fixture.RealIs(watcher, WatcherXId, 0.0));

    // UnPossess 뒤 Pawn 쪽은 0 벡터다.
    REQUIRE(fixture.world->With<Controller>(player,
                                            [](Controller& value) noexcept { value.UnPossess(); }));
    REQUIRE(fixture.Tick());
    CHECK(fixture.JumpIs(onPawn, Vec3d()));
    CHECK(fixture.JumpIs(onPlayer, JumpValue));
    CHECK(logs.Warnings() == 0);
}

// bridge는 session 하나 전용이다: 다른 session install은 InvalidArgument(원인 로그)이고, 같은
// session의 다시 묶기(새 runtime)는 다시 install한다.
TEST(ScriptInput_OneSessionPerBridge) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    ScriptSession other(fixture.allocator);
    StringBuilder<256> reason(fixture.allocator);
    auto refused =
        ScriptInputBridge::Install(&fixture.bridge, other, *fixture.session.Runtime(), reason);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
    CHECK(Mentions(reason.View(), "the script input bridge already serves another script session"));
    CHECK(logs.Contains("Script input bridge refused a second script session"));
    CHECK(fixture.bridge.Session() == &fixture.session);

    // 같은 session: World를 끝내고 새 World로 다시 묶으면 새 runtime에 다시 install한다.
    fixture.Retire();
    CHECK(fixture.session.Runtime() == nullptr);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    REQUIRE(!player.IsNull());
    REQUIRE(fixture.Inject(player));
    const ObjectHandle reader = fixture.AddReader(player);
    REQUIRE(!reader.IsNull());
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.Tick());
    CHECK(fixture.JumpIs(reader, JumpValue));
}

} // namespace script_input_bridge_tests_file
