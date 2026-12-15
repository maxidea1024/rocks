#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Components/InputComponent.generated.h>
#include <Gameplay/Components/InputComponent.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/ActionNameDictionary.h>
#include <InputActions/ActionNameDictionaryBuilder.h>
#include <InputActions/InputActionData.h>
#include <InputActions/InputTrigger.h>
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
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <stdio.h>

// ScriptInput bridge 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D5 — EI5c2b):
// session 확장이 넣은 `InputAction` 리터럴(사전 번호 host 값 — 같은 이름 같은 값, 다른 이름 다른
// 값, 모르는 이름·이름 지정 인자·사전 없음 거부)과 `InputAction.Value`(부른 instance의 플레이어 —
// PlayerController 자신의 Sparks component, 조종 Pawn의 Sparks component, 조종되지 않은 Pawn과
// World 서비스는 0 벡터), `InputAction?` 있음·없음, 다른 session install 거부를 본다. phase
// 이벤트(24.8절 c3-D4 — EI5c3b)는 phase 다섯, instance마다 자기 플레이어만, PlayerController
// 층·조종 Pawn 층·`EnableInput` 전후 일반 Actor, 스택 막기, 같은 instance의 handler·대기 한 묶음,
// 연결·끊기 수(UnPossess 뒤 Possess·파괴)를 본다. `InputAction.Find`(24.11절 c4-D2 — EI5c4a)는
// 있는 이름이 리터럴과 같고 모르는 이름·빈 문자열이 null이다.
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

// Listener는 Jump phase 다섯을 handler로 세고, Fire.Started handler 안에서 Jump.Started를
// 기다린다(같은 instance의 handler와 대기가 묶음 하나를 같이 쓴다).
class Listener : ScriptableComponent {
    var Jump: InputAction = Action("Jump");
    var Fire: InputAction = Action("Fire");
    var Started: int = 0;
    var Triggered: int = 0;
    var Ongoing: int = 0;
    var Completed: int = 0;
    var Cancelled: int = 0;
    var Awaited: int = 0;

    on Jump.Started() { Started = Started + 1; }
    on Jump.Triggered() { Triggered = Triggered + 1; }
    on Jump.Ongoing() { Ongoing = Ongoing + 1; }
    on Jump.Completed() { Completed = Completed + 1; }
    on Jump.Cancelled() { Cancelled = Cancelled + 1; }

    @skipWhileBusy
    on Fire.Started() {
        await Jump.Started;
        Awaited = Awaited + 1;
    }
}

// Finder는 Tick마다 이름으로 액션을 찾는다(있는 이름·모르는 이름·빈 문자열).
class Finder : ScriptableComponent {
    var Name: string = "Jump";
    var Found = false;
    var SameAsLiteral = false;
    var FoundX: float = 9.0;
    var Missing = false;
    var Empty = false;

    on Tick() {
        if (let action = InputAction.Find(Name)) {
            Found = true;
            SameAsLiteral = action == Action("Jump") && action != Action("Fire");
            FoundX = action.Value.X;
        }
        Missing = InputAction.Find("Crouch") == null;
        let fallback = InputAction.Find("") ?? Action("Fire");
        Empty = fallback == Action("Fire");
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
{ "kind": "type", "name": "Game/Main.Listener", "id": "00000000000000000000000000000c03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Jump", "id": "00000000000000000000000000000c31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Fire", "id": "00000000000000000000000000000c32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Started", "id": "00000000000000000000000000000c33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Triggered", "id": "00000000000000000000000000000c34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Ongoing", "id": "00000000000000000000000000000c35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Completed", "id": "00000000000000000000000000000c36", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Cancelled", "id": "00000000000000000000000000000c37", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Listener.Awaited", "id": "00000000000000000000000000000c38", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Finder", "id": "00000000000000000000000000000c04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Name", "id": "00000000000000000000000000000c41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Found", "id": "00000000000000000000000000000c42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.SameAsLiteral", "id": "00000000000000000000000000000c43", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.FoundX", "id": "00000000000000000000000000000c44", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Missing", "id": "00000000000000000000000000000c45", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Finder.Empty", "id": "00000000000000000000000000000c46", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Watcher", "id": "00000000000000000000000000000c02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Jump", "id": "00000000000000000000000000000c21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.X", "id": "00000000000000000000000000000c22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Watcher.Reads", "id": "00000000000000000000000000000c23", "aliases": [], "retired": false }
] })json";

constexpr StringView Package =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Watcher"] })";
// 컴파일 거부 시험의 패키지다(service 없음).
constexpr StringView PlainPackage = R"({ name: "Game", sparks: 1, profile: "full" })";

constexpr TypeId ReaderType{0, 0xc01};
constexpr Guid ReaderXId{0, 0xc14};
constexpr Guid ReaderYId{0, 0xc15};
constexpr Guid ReaderZId{0, 0xc16};
constexpr Guid ReaderFireXId{0, 0xc17};
constexpr Guid ReaderSpareReadId{0, 0xc18};
constexpr Guid ReaderSameId{0, 0xc19};
constexpr Guid ReaderDifferId{0, 0xc1a};
constexpr Guid ReaderReadsId{0, 0xc1b};
constexpr TypeId ListenerType{0, 0xc03};
constexpr Guid ListenerStartedId{0, 0xc33};
constexpr Guid ListenerTriggeredId{0, 0xc34};
constexpr Guid ListenerOngoingId{0, 0xc35};
constexpr Guid ListenerCompletedId{0, 0xc36};
constexpr Guid ListenerCancelledId{0, 0xc37};
constexpr Guid ListenerAwaitedId{0, 0xc38};
constexpr TypeId FinderType{0, 0xc04};
constexpr Guid FinderFoundId{0, 0xc42};
constexpr Guid FinderSameAsLiteralId{0, 0xc43};
constexpr Guid FinderFoundXId{0, 0xc44};
constexpr Guid FinderMissingId{0, 0xc45};
constexpr Guid FinderEmptyId{0, 0xc46};
constexpr Guid WatcherXId{0, 0xc22};
constexpr Guid WatcherReadsId{0, 0xc23};

// 주입 값이다(Jump는 3축, Fire는 bool).
const Vec3d JumpValue(0.25, -0.5, 2.0);
const Vec3d FireValue(1.0, 0.0, 0.0);

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// Listener 하나의 묶음 수다(Jump phase 다섯 + Fire.Started — Jump.Started 대기는 handler 묶음을
// 같이 쓴다).
constexpr usize ListenerBindings = 6;
// Hold 트리거 시간이다(프레임 2와 3 사이 — 1프레임 Started, 2프레임 Ongoing, 3프레임부터
// Triggered).
constexpr float HoldSeconds = 2.5f / 60.0f;

// Listener가 센 phase handler 수다.
struct PhaseCounts {
    int64 started = 0;
    int64 triggered = 0;
    int64 ongoing = 0;
    int64 completed = 0;
    int64 cancelled = 0;
};

input::InputTrigger HoldFor(float seconds) noexcept {
    input::InputTrigger trigger;
    trigger.type = input::InputTriggerType::Hold;
    trigger.holdTime = seconds;
    return trigger;
}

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

    // 창 사전 방식 bridge다(34장 e3-D8). dictionaryInWindow가 거짓이면 World 창에 사전이 없다.
    Fixture(ScriptInputBridge::WindowActionsTag, bool dictionaryInWindow) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          actions(allocator), bridge(ScriptInputBridge::WindowActions), session(allocator),
          reason(allocator), windowed(true), windowActions(dictionaryInWindow) {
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
        desc.outerSubsystems = windowed ? OuterSubsystemLookup{&FindWindow, this}
                                        : OuterSubsystemLookup{&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool Start() noexcept {
        world = Make(1);
        if (!world || !world->Initialize()) {
            for (uint32 i = 0; i < CapturedWarnings.count; ++i) {
            }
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
        return Press(player, "Jump") && Press(player, "Fire");
    }

    // player의 평가기에 액션 하나의 연속 주입을 건다(Jump는 3축 JumpValue, Fire는 bool 참).
    // triggers가 비면 액션 기본(Down)이다.
    bool Press(ObjectHandle player, StringView name,
               Span<const input::InputTrigger> triggers = {}) noexcept {
        const bool jump = name == "Jump";
        const input::InputValueType type =
            jump ? input::InputValueType::Axis3D : input::InputValueType::Boolean;
        input::InputActionData action(allocator);
        action.id = actions.IdOf(actions.Find(name));
        action.settings.valueType = type;
        const input::InputValue value(type, jump ? JumpValue : FireValue);
        auto injected =
            world->With<PlayerController>(player, [&](PlayerController& controller) noexcept {
                return controller.ActionInput().StartContinuousInjection(action, value, triggers);
            });
        return injected ? true : FailWith("inject", ErrorCodeName(injected.Error()));
    }

    // 연속 주입을 멈춘다(다음 평가에서 놓기).
    bool Release(ObjectHandle player, StringView name) noexcept {
        const Guid id = actions.IdOf(actions.Find(name));
        auto stopped =
            world->With<PlayerController>(player, [&](PlayerController& controller) noexcept {
                return controller.ActionInput().StopContinuousInjection(id);
            });
        return stopped ? true : FailWith("release", name);
    }

    // count번 Tick한다.
    bool Ticks(usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (!Tick()) {
                return FailWith("tick", "failed");
            }
        }

        return true;
    }

    ObjectHandle AddListener(ObjectHandle actor) noexcept {
        auto listener = world->AddComponent(actor, ListenerType);
        return listener ? listener.Value() : ObjectHandle{};
    }

    ObjectHandle SpawnPlain() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    // player가 actor 입력을 켠다(일반 Actor면 그 첫 InputComponent를 Push — 그 handle).
    ObjectHandle EnableInput(ObjectHandle player, ObjectHandle actor) noexcept {
        auto enabled =
            world->With<PlayerController>(player, [actor](PlayerController& controller) noexcept {
                return controller.EnableInput(actor);
            });
        return enabled ? enabled.Value() : ObjectHandle{};
    }

    bool PhasesAre(ObjectHandle listener, const PhaseCounts& expected) noexcept {
        return IntIs(listener, ListenerStartedId, expected.started) &&
               IntIs(listener, ListenerTriggeredId, expected.triggered) &&
               IntIs(listener, ListenerOngoingId, expected.ongoing) &&
               IntIs(listener, ListenerCompletedId, expected.completed) &&
               IntIs(listener, ListenerCancelledId, expected.cancelled);
    }

    bool StartedIs(ObjectHandle listener, int64 expected) noexcept {
        return IntIs(listener, ListenerStartedId, expected);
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
    // 창 사전 방식이면 World 창이 session과(windowActions면) 사전을 내놓는다.
    bool windowed = false;
    bool windowActions = false;

private:
    // 창 사전 방식의 바깥 창이다(GameInstance 창처럼 사전 키에 사전을 돌려준다).
    static void* FindWindow(const void* context, SubsystemKey key) noexcept {
        auto& self = *static_cast<Fixture*>(const_cast<void*>(context));
        if (key == SubsystemKeyOf<ScriptSession>()) {
            return &self.session;
        }

        if (self.windowActions && key == SubsystemKeyOf<input::ActionNameDictionary>()) {
            return &self.actions;
        }

        return nullptr;
    }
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

// 액션 id 변환(ScriptRuntime 23장 27.13절 g5-D2): 사전 번호 host 값 ↔ 액션 실효 id(`IdOf`·
// `FindById`). 리터럴 값과 엔진 id가 왕복하고, 사전에 없는 번호·id는 원인 로그 뒤 거부다.
TEST(ScriptInput_ActionIds) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ScriptHost& host = fixture.session.Runtime()->Host();
    const input::ActionNameIndex fire = fixture.actions.Find("Fire");
    REQUIRE(fire != input::NoActionName);
    const Guid fireId = fixture.actions.IdOf(fire);
    const uint64 fireValue = MakeScriptHostValue(ScriptHostValueKind::InputAction, fire);

    Guid id{};
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, fireValue, "Probe", id));
    CHECK(id == fireId);
    auto back = host.HostValueOfId(ScriptHostValueKind::InputAction, fireId, "Probe");
    REQUIRE(back);
    CHECK(back.Value() == fireValue);
    const Guid jumpId = fixture.actions.IdOf(fixture.actions.Find("Jump"));
    auto jump = host.HostValueOfId(ScriptHostValueKind::InputAction, jumpId, "Probe");
    REQUIRE(jump);
    CHECK(jump.Value() != fireValue);

    const uint64 unknownValue =
        MakeScriptHostValue(ScriptHostValueKind::InputAction, ScriptHostValueIndexMask);
    CHECK(host.HostValueToId(ScriptHostValueKind::InputAction, unknownValue, "Probe", id).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(host.HostValueOfId(ScriptHostValueKind::InputAction, Guid{0x51, 0x52}, "Probe").Error() ==
          ErrorCode::InvalidArgument);
    CHECK(logs.Contains("which its bridge does not know"));
    CHECK(logs.Contains("was not taken by host value kind"));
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

// 창 사전 방식은 묶는 World의 창에서 사전을 찾아 리터럴을 묶는다(34장 e-D3·e3-D8).
TEST(ScriptInput_WindowActionsFindTheDictionary) {
    Logs logs;
    Fixture fixture(ScriptInputBridge::WindowActions, true);
    REQUIRE(fixture.prepared);
    CHECK(fixture.bridge.Actions() == nullptr);
    REQUIRE(fixture.Start());
    CHECK(fixture.bridge.Actions() == &fixture.actions);
    const ObjectHandle player = fixture.SpawnPlayer();
    REQUIRE(!player.IsNull());
    REQUIRE(fixture.Inject(player));
    const ObjectHandle reader = fixture.AddReader(player);
    REQUIRE(!reader.IsNull());
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.JumpIs(reader, JumpValue));

    // session을 닫은 뒤 사전 없는 창의 묶기는 실패하고, 앞 runtime 때의 사전을 남기지 않는다.
    fixture.Retire();
    fixture.windowActions = false;
    fixture.world = fixture.Make(2);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.bridge.Actions() == nullptr);
}

// 창에 사전이 없으면 첫 묶기(install)가 NotFound와 원인 문장으로 실패한다(조용히 사전 없는
// runtime을 만들지 않는다).
TEST(ScriptInput_WindowActionsNeedADictionary) {
    Logs logs;
    Fixture fixture(ScriptInputBridge::WindowActions, false);
    REQUIRE(fixture.prepared);
    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(fixture.bridge.Actions() == nullptr);
    CHECK(logs.Contains("the World's outer window has no input action dictionary; open Game "
                        "Worlds through a GameInstance"));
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

// phase 다섯: Hold 트리거로 Started → Ongoing → Triggered(매 프레임) → 놓아 Completed, 다시 눌러
// Started 뒤 Hold 전에 놓아 Cancelled. 묶음은 Listener 하나에 6이다. phase 이벤트 묶기는 서술자
// `x>void`만 받는다.
TEST(ScriptInput_PhaseEventsFive) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    REQUIRE(!player.IsNull());
    const ObjectHandle listener = fixture.AddListener(player);
    REQUIRE(!listener.IsNull());
    CHECK(fixture.bridge.BindingCount() == ListenerBindings);

    const input::InputTrigger hold[] = {HoldFor(HoldSeconds)};
    REQUIRE(fixture.Press(player, "Jump", hold));
    REQUIRE(fixture.Ticks(4)); // Started, Ongoing, Triggered, Triggered
    REQUIRE(fixture.Release(player, "Jump"));
    REQUIRE(fixture.Ticks(2)); // Completed, (전달)
    CHECK(fixture.PhasesAre(listener, {1, 2, 1, 1, 0}));

    REQUIRE(fixture.Press(player, "Jump", hold));
    REQUIRE(fixture.Ticks(1)); // Started
    REQUIRE(fixture.Release(player, "Jump"));
    REQUIRE(fixture.Ticks(2)); // Cancelled, (전달)
    CHECK(fixture.PhasesAre(listener, {2, 2, 1, 1, 1}));

    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Event;
    request.name = "InputAction.Ongoing";
    request.descriptor = "x>b";
    StringBuilder<256> reason(fixture.allocator);
    auto wrong = fixture.session.Runtime()->Host().Bind(request, reason);
    REQUIRE(!wrong);
    CHECK(Mentions(reason.View(), "does not match the input phase event signature 'x>void'"));
    CHECK(logs.Warnings() == 0);
}

// instance마다 자기 플레이어만: 플레이어 A의 입력은 A의 PlayerController 층과 A가 조종하는 Pawn
// 층에만 가고 B 쪽은 받지 않는다. 일반 Actor는 `EnableInput` 전에는 받지 않고 뒤에는 받는다.
TEST(ScriptInput_PhaseEventsOwnPlayer) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle playerA = fixture.SpawnPlayer();
    const ObjectHandle playerB = fixture.SpawnPlayer();
    const ObjectHandle pawnA = fixture.SpawnPawn();
    const ObjectHandle pawnB = fixture.SpawnPawn();
    const ObjectHandle plain = fixture.SpawnPlain();
    REQUIRE(!playerA.IsNull());
    REQUIRE(!playerB.IsNull());
    REQUIRE(!pawnA.IsNull());
    REQUIRE(!pawnB.IsNull());
    REQUIRE(!plain.IsNull());
    REQUIRE(fixture.Possess(playerA, pawnA));
    REQUIRE(fixture.Possess(playerB, pawnB));
    const ObjectHandle onA = fixture.AddListener(playerA);
    const ObjectHandle onB = fixture.AddListener(playerB);
    const ObjectHandle onPawnA = fixture.AddListener(pawnA);
    const ObjectHandle onPawnB = fixture.AddListener(pawnB);
    const ObjectHandle onPlain = fixture.AddListener(plain);
    for (const ObjectHandle listener : {onA, onB, onPawnA, onPawnB, onPlain}) {
        REQUIRE(!listener.IsNull());
    }

    CHECK(fixture.bridge.BindingCount() == 5 * ListenerBindings);
    REQUIRE(fixture.Press(playerA, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onA, 1));
    CHECK(fixture.StartedIs(onPawnA, 1));
    CHECK(fixture.StartedIs(onB, 0));
    CHECK(fixture.StartedIs(onPawnB, 0));
    CHECK(fixture.StartedIs(onPlain, 0));

    // 일반 Actor: EnableInput이 스크립트 입력 컴포넌트(첫 InputComponent)를 Push한다.
    REQUIRE(!fixture.EnableInput(playerA, plain).IsNull());
    REQUIRE(fixture.Release(playerA, "Jump"));
    REQUIRE(fixture.Ticks(1));
    REQUIRE(fixture.Press(playerA, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onPlain, 1));
    CHECK(fixture.StartedIs(onA, 2));
    CHECK(fixture.StartedIs(onPawnA, 2));

    // B의 입력은 B 쪽에만 간다.
    REQUIRE(fixture.Press(playerB, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onB, 1));
    CHECK(fixture.StartedIs(onPawnB, 1));
    CHECK(fixture.StartedIs(onA, 2));
    CHECK(fixture.StartedIs(onPlain, 1));
    CHECK(logs.Warnings() == 0);
}

// 스택 막기: 일반 Actor의 Push한 컴포넌트가 막으면 아래 층(조종 Pawn·PlayerController)은 받지
// 않는다. 막기를 풀면 모두 받는다.
TEST(ScriptInput_PhaseEventsStackBlock) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    const ObjectHandle pawn = fixture.SpawnPawn();
    const ObjectHandle plain = fixture.SpawnPlain();
    REQUIRE(!player.IsNull());
    REQUIRE(!pawn.IsNull());
    REQUIRE(!plain.IsNull());
    REQUIRE(fixture.Possess(player, pawn));
    const ObjectHandle onPlayer = fixture.AddListener(player);
    const ObjectHandle onPawn = fixture.AddListener(pawn);
    const ObjectHandle onPlain = fixture.AddListener(plain);
    REQUIRE(!onPlayer.IsNull());
    REQUIRE(!onPawn.IsNull());
    REQUIRE(!onPlain.IsNull());
    const ObjectHandle pushed = fixture.EnableInput(player, plain);
    REQUIRE(!pushed.IsNull());
    REQUIRE(fixture.world->With<InputComponent>(
        pushed, [](InputComponent& input) noexcept { input.SetBlockInput(true); }));

    REQUIRE(fixture.Press(player, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onPlain, 1));
    CHECK(fixture.StartedIs(onPawn, 0));
    CHECK(fixture.StartedIs(onPlayer, 0));

    REQUIRE(fixture.world->With<InputComponent>(
        pushed, [](InputComponent& input) noexcept { input.SetBlockInput(false); }));
    REQUIRE(fixture.Release(player, "Jump"));
    REQUIRE(fixture.Ticks(1));
    REQUIRE(fixture.Press(player, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onPlain, 2));
    CHECK(fixture.StartedIs(onPawn, 1));
    CHECK(fixture.StartedIs(onPlayer, 1));
    CHECK(logs.Warnings() == 0);
}

// 연결·끊기 수: 같은 instance의 handler와 대기는 묶음 하나를 같이 쓰고, UnPossess한 Pawn의 묶음은
// 남아 다시 Possess하면 받는다. Actor 파괴·Component 파괴는 그 instance의 묶음을 모두 지운다.
TEST(ScriptInput_PhaseBindingCounts) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    const ObjectHandle pawn = fixture.SpawnPawn();
    REQUIRE(!player.IsNull());
    REQUIRE(!pawn.IsNull());
    REQUIRE(fixture.Possess(player, pawn));
    const ObjectHandle onPawn = fixture.AddListener(pawn);
    REQUIRE(!onPawn.IsNull());
    CHECK(fixture.bridge.BindingCount() == ListenerBindings);
    const ObjectHandle onPlayer = fixture.AddListener(player);
    REQUIRE(!onPlayer.IsNull());
    CHECK(fixture.bridge.BindingCount() == 2 * ListenerBindings);

    // Fire.Started handler가 Jump.Started를 기다린다 — 묶음 수는 그대로다.
    REQUIRE(fixture.Press(player, "Fire"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.bridge.BindingCount() == 2 * ListenerBindings);
    CHECK(fixture.IntIs(onPawn, ListenerAwaitedId, 0));
    REQUIRE(fixture.Press(player, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.IntIs(onPawn, ListenerAwaitedId, 1));
    CHECK(fixture.IntIs(onPlayer, ListenerAwaitedId, 1));
    CHECK(fixture.StartedIs(onPawn, 1));
    CHECK(fixture.StartedIs(onPlayer, 1));
    CHECK(fixture.bridge.BindingCount() == 2 * ListenerBindings);

    // UnPossess: Pawn 묶음은 남지만 Pawn 층이 없어 받지 않는다.
    REQUIRE(fixture.world->With<Controller>(player,
                                            [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(fixture.bridge.BindingCount() == 2 * ListenerBindings);
    REQUIRE(fixture.Release(player, "Jump"));
    REQUIRE(fixture.Ticks(1));
    REQUIRE(fixture.Press(player, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onPawn, 1));
    CHECK(fixture.StartedIs(onPlayer, 2));

    // 다시 Possess하면 Pawn 층으로 다시 받는다.
    REQUIRE(fixture.Possess(player, pawn));
    REQUIRE(fixture.Release(player, "Jump"));
    REQUIRE(fixture.Ticks(1));
    REQUIRE(fixture.Press(player, "Jump"));
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.StartedIs(onPawn, 2));
    CHECK(fixture.StartedIs(onPlayer, 3));

    // 파괴: Pawn Actor 파괴는 Pawn 쪽, Component 파괴는 PlayerController 쪽 묶음을 지운다.
    REQUIRE(fixture.world->DestroyActor(pawn));
    REQUIRE(fixture.Ticks(1));
    CHECK(fixture.bridge.BindingCount() == ListenerBindings);
    REQUIRE(fixture.world->DestroyComponent(onPlayer));
    REQUIRE(fixture.Ticks(1));
    CHECK(fixture.bridge.BindingCount() == 0);
    REQUIRE(
        fixture.world->With<PlayerController>(player, [](PlayerController& controller) noexcept {
            CHECK(controller.ActionBindings().BindingCount() == 0);
        }));
    CHECK(logs.Warnings() == 0);
}

// `InputAction.Find`(c4-D2): 있는 이름은 리터럴과 같은 값이고 `Value`가 그 액션이다. 모르는 이름·빈
// 문자열은 null이다. 묶기는 서술자 `s>?<x>`만 받고, 인자 형식이 틀리면 컴파일 오류다.
TEST(ScriptInput_FindByName) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Start());
    const ObjectHandle player = fixture.SpawnPlayer();
    REQUIRE(!player.IsNull());
    REQUIRE(fixture.Inject(player));
    auto finder = fixture.world->AddComponent(player, FinderType);
    REQUIRE(finder);
    REQUIRE(fixture.Ticks(2));
    CHECK(fixture.BoolIs(finder.Value(), FinderFoundId, true));
    CHECK(fixture.BoolIs(finder.Value(), FinderSameAsLiteralId, true));
    CHECK(fixture.RealIs(finder.Value(), FinderFoundXId, JumpValue.x));
    CHECK(fixture.BoolIs(finder.Value(), FinderMissingId, true));
    CHECK(fixture.BoolIs(finder.Value(), FinderEmptyId, true));

    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::LanguageFunction;
    request.name = "InputAction.Find";
    request.descriptor = "s>x";
    StringBuilder<256> reason(fixture.allocator);
    auto wrong = fixture.session.Runtime()->Host().Bind(request, reason);
    REQUIRE(!wrong);
    CHECK(Mentions(reason.View(), "does not match the host signature 's>?<x>'"));
    request.descriptor = "s>?<x>";
    reason.Clear();
    CHECK(fixture.session.Runtime()->Host().Bind(request, reason).IsOk());

    Compiled bad(fixture.allocator);
    const sparks::BytecodeModule* refused = bad.Build(
        fixture.schema.View(), "fn Probe(): bool { return InputAction.Find(1) == null; }\n",
        "Bad.spark", R"json({ "schema": 1, "entries": [] })json", PlainPackage);
    CHECK(refused == nullptr);
    CHECK(Mentions(bad.FirstDiagnostic(), "string"));
    CHECK(logs.Warnings() == 0);
}

} // namespace script_input_bridge_tests_file
