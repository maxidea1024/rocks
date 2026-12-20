#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/AiModule.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiMessage.h>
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

// Sparks 스크립트 task 노드 시험이다(Docs/Design/AiRuntime 14장 AI7a — 14.11절·14.12절): template
// 검사, 노드 객체 수명(BT instance마다 World에 만들고 정지 때 파괴, 하위 트리 보관·되살림은 같은
// 객체), 호출 규칙(구현 없음·AI 버전 우선·AI 버전만 경고·`base.` 호출), task 실행(동기 결과·tick
// 끝·중단·강제 정지·간격·메시지), 만들기 실패. Sparks 클래스는 동작마다 하나씩 둔다(필드로 동작을
// 바꾸면 객체 만들기와 첫 실행 사이의 시점에 기댄다). 스크립트 task 뒤의 "Next"는 늘 실행 중으로
// 남아 트리가 끝나지 않게 한다 — 트리 완료가 객체를 파괴하는 frame과 판정을 떼어 놓는다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace bt_script_node_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;
constexpr double Frame = 1.0 / 60.0;
// 조건을 기다리는 frame 상한이다.
constexpr int MaxFrames = 120;
// tick 간격 시험 값(초)이다 — frame 1/60 s의 2.4배라 3 frame마다 한 번이다.
constexpr float TickEvery = 0.04f;
constexpr int FramesAfterFirstTick = 6;
// 3 frame 간격의 지난 시간이다(UE FIntervalCountdown — interval − 남은 시간).
constexpr float ThreeFrames = static_cast<float>(3.0 * Frame);
// float 지난 시간 비교 허용치다.
constexpr float DeltaTolerance = 1.0e-4f;
// 하위 트리를 몇 번 다시 들어가 본다.
constexpr int64 SubtreeEntries = 3;
// 하위 트리 task가 멈춘 뒤 stack이 가라앉기를 기다리는 frame 수다.
constexpr int SettleFrames = 5;
// 메시지 요청 id다(맞는 것·다른 것).
constexpr int32 WaitedRequest = 7;
constexpr uint32 OtherRequest = 8;
constexpr uint32 AnyRequest = 123;
// WorldDesc::context 앞 칸이다(뒤 칸은 World마다 늘린다 — 살아 있는 World끼리 겹치지 않는다).
constexpr uint64 ScriptBtContext = 0x42545343ull;

uint32 scriptBtWorldsMade = 0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Pawn", "id": @{Pawn}, "kind": "object" },
{ "name": "AiController", "id": @{AiController}, "kind": "object" },
{ "name": "BtScriptTask", "id": @{BtScriptTask}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "ReceiveExecute", "id": @{BtScriptTask:ReceiveExecute}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveExecuteAi", "id": @{BtScriptTask:ReceiveExecuteAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveAbort", "id": @{BtScriptTask:ReceiveAbort}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveAbortAi", "id": @{BtScriptTask:ReceiveAbortAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveTick", "id": @{BtScriptTask:ReceiveTick}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "ReceiveTickAi", "id": @{BtScriptTask:ReceiveTickAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "FinishExecute", "id": @{BtScriptTask:FinishExecute}, "parameters": [ { "name": "success", "type": "bool" } ] },
  { "name": "FinishAbort", "id": @{BtScriptTask:FinishAbort} },
  { "name": "IsTaskExecuting", "id": @{BtScriptTask:IsTaskExecuting}, "returns": "bool" },
  { "name": "IsTaskAborting", "id": @{BtScriptTask:IsTaskAborting}, "returns": "bool" } ] }
] })";

// 동작마다 클래스 하나다. 필드는 C++가 읽는 기록이다.
constexpr StringView Program = R"(class Quick : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishExecute(true);
    }
}

class Failing : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishExecute(false);
    }
}

// 실행 중으로 남고 tick 셋째에 끝난다. 중단은 FinishAbort를 기다린다.
class Patient : BtScriptTask {
    var Runs: int = 0;
    var Ticks: int = 0;
    var Aborts: int = 0;
    var Seen: int = 0;
    var AbortSeen: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        if (IsTaskExecuting()) {
            Seen = 1;
        }
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        if (Ticks >= 3) {
            FinishExecute(true);
        }
    }

    override fn ReceiveAbort(_: Actor?) {
        Aborts = Aborts + 1;
        if (IsTaskAborting()) {
            AbortSeen = 1;
        }
    }
}

// 실행 중으로 남고, 중단 안에서 FinishExecute로 끝낸다(중단 결과 Succeeded — UE 그대로).
class Yielding : BtScriptTask {
    var Runs: int = 0;
    var Aborts: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
    }

    override fn ReceiveAbort(_: Actor?) {
        Aborts = Aborts + 1;
        FinishExecute(true);
    }
}

// tick만 구현한다(실행은 latent로 시작한다). Last는 마지막 지난 시간이다.
class Ticker : BtScriptTask {
    var Ticks: int = 0;
    var Last: float32 = 0.0;

    override fn ReceiveTick(_: Actor?, deltaSeconds: float32) {
        Ticks = Ticks + 1;
        Last = deltaSeconds;
    }
}

// 아무것도 구현하지 않는다(Failed).
class Idle : BtScriptTask {
    var Runs: int = 0;
}

class Smart : BtScriptTask {
    var Ai: int = 0;
    var Plain: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
        FinishExecute(true);
    }

    override fn ReceiveExecute(_: Actor?) {
        Plain = Plain + 1;
        FinishExecute(true);
    }
}

class AiOnly : BtScriptTask {
    var Ai: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
        FinishExecute(true);
    }
}

// 실행 안 FinishAbort는 그 호출의 결과 Aborted다.
class Quitter : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishAbort();
    }
}

// 실행 중으로 남는다(메시지가 끝낸다).
class Waiter : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
    }
}

// AI 버전 실행·tick·중단이다. 일반 tick도 있지만 AiController 주인이면 부르지 않는다.
class AiLatent : BtScriptTask {
    var Ai: int = 0;
    var Ticks: int = 0;
    var Plain: int = 0;
    var Aborts: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
    }

    override fn ReceiveTickAi(_: AiController?, _: Pawn?, _: float32) {
        Ticks = Ticks + 1;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Plain = Plain + 1;
    }

    override fn ReceiveAbortAi(_: AiController?, _: Pawn?) {
        Aborts = Aborts + 1;
    }
}

// 재정의 안에서 기반(C++ 빈 본문)을 부른다 — 구현 없음으로 보지 않는다(AID98).
class Based : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(owner: Actor?) {
        Runs = Runs + 1;
        base.ReceiveExecute(owner);
        FinishExecute(true);
    }
}

// 하위 트리 안에서 자기 instance 상태를 본다.
class Looper : BtScriptTask {
    var Runs: int = 0;
    var Seen: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        if (IsTaskExecuting()) {
            Seen = Seen + 1;
        }
        FinishExecute(true);
    }
}
)";

constexpr TypeId QuickType{0, 0xb01};
constexpr TypeId FailingType{0, 0xb02};
constexpr TypeId PatientType{0, 0xb03};
constexpr TypeId YieldingType{0, 0xb04};
constexpr TypeId TickerType{0, 0xb05};
constexpr TypeId IdleType{0, 0xb06};
constexpr TypeId SmartType{0, 0xb07};
constexpr TypeId AiOnlyType{0, 0xb08};
constexpr TypeId QuitterType{0, 0xb09};
constexpr TypeId WaiterType{0, 0xb0a};
constexpr TypeId AiLatentType{0, 0xb0b};
constexpr TypeId BasedType{0, 0xb0c};
constexpr TypeId LooperType{0, 0xb0d};
// 어느 Registry에도 없는 클래스다(만들기 실패).
constexpr TypeId MissingType{0, 0xbff};

constexpr Guid QuickRunsId{0, 0xb11};
constexpr Guid FailingRunsId{0, 0xb21};
constexpr Guid PatientRunsId{0, 0xb31};
constexpr Guid PatientTicksId{0, 0xb32};
constexpr Guid PatientAbortsId{0, 0xb33};
constexpr Guid PatientSeenId{0, 0xb34};
constexpr Guid PatientAbortSeenId{0, 0xb35};
constexpr Guid TickerTicksId{0, 0xb51};
constexpr Guid TickerLastId{0, 0xb52};
constexpr Guid IdleRunsId{0, 0xb61};
constexpr Guid SmartAiId{0, 0xb71};
constexpr Guid SmartPlainId{0, 0xb72};
constexpr Guid AiOnlyAiId{0, 0xb81};
constexpr Guid QuitterRunsId{0, 0xb91};
constexpr Guid WaiterRunsId{0, 0xba1};
constexpr Guid AiLatentAiId{0, 0xbb1};
constexpr Guid AiLatentTicksId{0, 0xbb2};
constexpr Guid AiLatentPlainId{0, 0xbb3};
constexpr Guid AiLatentAbortsId{0, 0xbb4};
constexpr Guid BasedRunsId{0, 0xbc1};
constexpr Guid LooperRunsId{0, 0xbd1};
constexpr Guid LooperSeenId{0, 0xbd2};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Quick", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Failing", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Patient", "id": "00000000000000000000000000000b03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Yielding", "id": "00000000000000000000000000000b04", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Ticker", "id": "00000000000000000000000000000b05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Idle", "id": "00000000000000000000000000000b06", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Smart", "id": "00000000000000000000000000000b07", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.AiOnly", "id": "00000000000000000000000000000b08", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Quitter", "id": "00000000000000000000000000000b09", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Waiter", "id": "00000000000000000000000000000b0a", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.AiLatent", "id": "00000000000000000000000000000b0b", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Based", "id": "00000000000000000000000000000b0c", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Looper", "id": "00000000000000000000000000000b0d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Quick.Runs", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Failing.Runs", "id": "00000000000000000000000000000b21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Patient.Runs", "id": "00000000000000000000000000000b31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Patient.Ticks", "id": "00000000000000000000000000000b32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Patient.Aborts", "id": "00000000000000000000000000000b33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Patient.Seen", "id": "00000000000000000000000000000b34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Patient.AbortSeen", "id": "00000000000000000000000000000b35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Yielding.Runs", "id": "00000000000000000000000000000b41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Yielding.Aborts", "id": "00000000000000000000000000000b42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ticker.Ticks", "id": "00000000000000000000000000000b51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ticker.Last", "id": "00000000000000000000000000000b52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Idle.Runs", "id": "00000000000000000000000000000b61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Smart.Ai", "id": "00000000000000000000000000000b71", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Smart.Plain", "id": "00000000000000000000000000000b72", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.AiOnly.Ai", "id": "00000000000000000000000000000b81", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Quitter.Runs", "id": "00000000000000000000000000000b91", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Waiter.Runs", "id": "00000000000000000000000000000ba1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.AiLatent.Ai", "id": "00000000000000000000000000000bb1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.AiLatent.Ticks", "id": "00000000000000000000000000000bb2", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.AiLatent.Plain", "id": "00000000000000000000000000000bb3", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.AiLatent.Aborts", "id": "00000000000000000000000000000bb4", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Based.Runs", "id": "00000000000000000000000000000bc1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Looper.Runs", "id": "00000000000000000000000000000bd1", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Looper.Seen", "id": "00000000000000000000000000000bd2", "aliases": [], "retired": false }
] })json";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 시험 트리 이름이다(로그 비교·조종 값).
constexpr StringView ScriptNodeName = "Script";
constexpr StringView NextName = "Next";
constexpr StringView HoldName = "Hold";
constexpr StringView MessageName = "Done";

// 로그 문구 조각이다(14.12절).
constexpr StringView CreateFailedText = "could not create script node Script";
constexpr StringView AiOnlyText =
    "Behavior tree script node Script implements only the AI version of ReceiveExecute";
constexpr StringView FinishOutsideText =
    "Behavior tree script task Script FinishExecute was called while the task is not executing";
constexpr StringView FinishAbortOutsideText =
    "Behavior tree script task Script FinishAbort was called while the task is not aborting";
constexpr StringView ForcedStopText = "stop was forced while tasks were aborting";

// 시험 트리 모양이다. Next는 늘 실행 중으로 남는다.
enum class ScriptShape : uint8 {
    // Sequence [Script, Next] — 스크립트가 성공하면 Next가 돈다.
    Sequence,
    // Selector [Script, Next] — 스크립트가 실패하면 Next가 돈다.
    Selector
};

// 타입·컴파일·session과 World 한 벌이다(Engine 없이 — 14.12절 시험 장면). 소멸은 소유 순서를
// 따른다: Shutdown → EndWorld → World 소멸 → session → 타입. 시험의 TreeEnv는 이것보다 먼저
// 선언한다(World 정리가 template 묶음의 시험 노드를 지우며 TreeEnv 기록을 쓴다).
struct ScriptBtWorld {
    ScriptBtWorld() noexcept
        : types(allocator), modules(types, allocator), names(allocator), schema(allocator),
          compiled(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~ScriptBtWorld() {
        if (world) {
            auto shut = world->Shutdown();
            CHECK(shut.IsOk() || FailWith("shutdown", ErrorCodeName(shut.Error())));
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Prepare() noexcept {
        if (!names.Initialize().IsOk()) {
            return FailWith("names", "initialize");
        }

        if (!RegisterScriptWorldTypes(modules) || !RegisterAiTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World를 만들고 BeginPlay까지 한다. scripts가 거짓이면 스크립트 session이 없는 World다.
    bool Start(bool scripts = true) noexcept {
        WorldDesc desc;
        desc.name = "ScriptNodes";
        desc.context = {ScriptBtContext, ++scriptBtWorldsMade};
        desc.timeStep = {Frame, 0.25, 8};
        desc.objects.names = &names;
        if (scripts) {
            desc.subsystems = ScriptOnly;
            desc.outerSubsystems = {&FindSession, &session};
        }

        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(world->Tick(Frame).IsOk());
        }
    }

    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit = MaxFrames) noexcept {
        for (int frame = 0; frame < limit; ++frame) {
            if (done()) {
                return true;
            }

            Frames(1);
        }

        return done();
    }

    // actor에 BehaviorTreeComponent를 붙인다(실패면 null).
    ObjectHandle AddBrain(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<BehaviorTreeComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // 일반 Actor에 붙인 brain이다.
    ObjectHandle ActorBrain() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? AddBrain(actor.Value()) : ObjectHandle{};
    }

    // Pawn을 가진 AiController에 붙인 brain이다.
    ObjectHandle ControllerBrain() noexcept {
        auto controller = world->SpawnActor<AiController>();
        auto pawn = world->SpawnActor<Pawn>();
        if (!controller || !pawn) {
            return {};
        }

        auto possessed =
            world->With<Controller>(controller.Value(), [&](Controller& value) noexcept {
                return value.Possess(pawn.Value());
            });
        return possessed ? AddBrain(controller.Value()) : ObjectHandle{};
    }

    Result<void> StartTree(ObjectHandle brain, const SharedPtr<const BehaviorTreeTemplateSet>& set,
                           BtExecutionMode mode = BtExecutionMode::SingleRun) noexcept {
        return world->With<BehaviorTreeComponent>(
            brain,
            [&](BehaviorTreeComponent& value) noexcept { return value.StartTree(set, mode); });
    }

    void StopTree(ObjectHandle brain, BtStopMode mode = BtStopMode::Safe) noexcept {
        CHECK(world->With<BehaviorTreeComponent>(
            brain, [mode](BehaviorTreeComponent& value) noexcept { value.StopTree(mode); }));
    }

    // brain이 쥔 첫 스크립트 노드 객체다(없으면 null).
    ObjectHandle NodeObject(ObjectHandle brain) noexcept {
        auto first =
            world->With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
                const Span<const ObjectHandle> held = value.ScriptNodeObjects();
                return held.Size() != 0 ? held[0] : ObjectHandle{};
            });
        return first ? first.Value() : ObjectHandle{};
    }

    usize NodeObjectCount(ObjectHandle brain) noexcept {
        auto count =
            world->With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
                return value.ScriptNodeObjects().Size();
            });
        return count ? count.Value() : 0;
    }

    usize StackSize(ObjectHandle brain) noexcept {
        auto size = world->With<BehaviorTreeComponent>(
            brain, [](BehaviorTreeComponent& value) noexcept { return value.InstanceStackSize(); });
        return size ? size.Value() : 0;
    }

    // 실행 중인 뿌리 트리 task name의 상태다(없으면 Inactive).
    BtTaskStatus Status(ObjectHandle brain, StringView name) noexcept {
        auto status =
            world->With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
                const BehaviorTreeTemplate* tree = value.RootTemplate();
                const BtRuntimeNode* node =
                    tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
                return node != nullptr && node->Kind() == BtRuntimeNodeKind::Task
                           ? value.TaskStatus(*static_cast<const BtRuntimeTask*>(node))
                           : BtTaskStatus::Inactive;
            });
        return status ? status.Value() : BtTaskStatus::Inactive;
    }

    // 파괴 요청 전의 생존 객체인지다.
    bool Alive(ObjectHandle object) noexcept {
        return world->Objects().DescribeOuter(world->Access(), object).IsOk();
    }

    // 노드 객체를 빌려 function(task)을 부른다(Borrow 동안만 — 빌리지 못하면 실패).
    template <class Function>
    bool OnTask(ObjectHandle object, Function&& function) noexcept {
        auto done = world->With<BtScriptTask>(object, Forward<Function>(function));
        return done.IsOk() || FailWith("task", ErrorCodeName(done.Error()));
    }

    Result<void> ReadField(ObjectHandle object, Guid id, FieldValue& value) noexcept {
        const PathStep step{id};
        return PathRead(world->Objects(), world->Access(), object,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    Result<int64> ReadInt(ObjectHandle object, Guid id) noexcept {
        FieldValue value(allocator);
        auto read = ReadField(object, id, value);
        return read ? Result<int64>::Success(value.signedInteger)
                    : Result<int64>::Failure(read.Error());
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        auto read = ReadInt(object, id);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value() != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld", static_cast<long long>(read.Value()));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    bool FloatNear(ObjectHandle object, Guid id, float expected) noexcept {
        FieldValue value(allocator);
        auto read = ReadField(object, id, value);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        const float actual = value.float32;
        const float difference = actual > expected ? actual - expected : expected - actual;
        if (difference > DeltaTolerance) {
            char text[64];
            snprintf(text, sizeof(text), "actual %f", static_cast<double>(actual));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    Name Intern(StringView text) noexcept {
        NamePool* names = world->Objects().Names();
        auto interned =
            names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
        return interned ? interned.Value() : Name{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

// shape 모양의 [스크립트 task "Script", 시험 task "Next"(늘 실행 중)] 트리다(에셋 id treeId).
struct ScriptTree {
    ScriptTree(ai_bt_test::TreeEnv& scene, uint64 treeId, TypeId scriptClass, ScriptShape shape,
               float tickInterval = -1.0f) noexcept {
        tree = scene.Tree(treeId);
        const ObjectHandle root = shape == ScriptShape::Sequence ? scene.Node<BtSequence>(tree)
                                                                 : scene.Node<BtSelector>(tree);
        script = scene.Node<BtTaskScriptNode>(tree, ScriptNodeName);
        if (BtTaskScriptNode* data = scene.Get<BtTaskScriptNode>(script); data != nullptr) {
            data->scriptClass = ClassRef<BtScriptTask>(scriptClass);
            data->tickInterval = tickInterval;
        }

        const ObjectHandle next = MakeTask(scene, tree, NextName);
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        ready =
            scene.SetRoot(tree, root) && scene.AddChild(root, script) && scene.AddChild(root, next);
        if (ready) {
            auto built = scene.Build(tree);
            ready = built.IsOk();
            if (ready) {
                set = built.Value();
            }
        }
    }

    ObjectHandle tree;
    ObjectHandle script;
    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

usize NextRuns(const ai_bt_test::TreeEnv& scene) noexcept {
    return scene.events.CountOf(NextName, ai_fixture::TestEventKind::Execute);
}

} // namespace

// template: 클래스 null·기반 자신은 거부(Error), 등록되지 않은 클래스는 template 때 받는다(해석은
// instance 때 — AID90).
TEST(BtScript_TemplateChecksClass) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 뿌리는 composite만 받는다 — Sequence 아래에 script node를 둔다.
    const ObjectHandle empty = scene.Tree(1);
    const ObjectHandle emptyRoot = scene.Node<BtSequence>(empty);
    const ObjectHandle emptyTask = scene.Node<BtTaskScriptNode>(empty, ScriptNodeName);
    REQUIRE(scene.SetRoot(empty, emptyRoot));
    REQUIRE(scene.AddChild(emptyRoot, emptyTask));
    auto noClass = scene.Build(empty);
    CHECK(!noClass);
    CHECK(logs.Contains("Behavior tree script node Script has no script class"));

    const ObjectHandle based = scene.Tree(2);
    const ObjectHandle baseRoot = scene.Node<BtSequence>(based);
    const ObjectHandle baseTask = scene.Node<BtTaskScriptNode>(based, ScriptNodeName);
    REQUIRE(scene.SetRoot(based, baseRoot));
    REQUIRE(scene.AddChild(baseRoot, baseTask));
    scene.Get<BtTaskScriptNode>(baseTask)->scriptClass = ClassRef<BtScriptTask>::Of<BtScriptTask>();
    auto baseClass = scene.Build(based);
    CHECK(!baseClass);
    CHECK(logs.Contains(
        "Behavior tree script node Script must use a Sparks class derived from BtScriptTask"));

    // Sparks 클래스는 에셋 Registry에 없다 — template은 TypeId만 쥔다.
    ScriptTree later(scene, 3, QuickType, ScriptShape::Sequence);
    CHECK(later.ready);
}

// 실행 안 FinishExecute(true)는 그 호출의 결과다(Sequence가 Next로 간다). 객체는 component 아래
// 하나이고 정지가 파괴한다.
TEST(BtScript_ExecuteFinishesInCall) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, QuickType, ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    const ObjectHandle node = world.NodeObject(brain);
    REQUIRE(!node.IsNull());
    CHECK(world.NodeObjectCount(brain) == 1);
    auto outer = world.world->Objects().GetOuter(world.world->Access(), node);
    CHECK((outer && outer.Value() == brain));
    CHECK(world.IntIs(node, QuickRunsId, 1));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);

    world.StopTree(brain);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 실행 안 FinishExecute(false)는 실패다(Selector가 Next로 간다). 구현이 없어도 실패다.
// FinishAbort는 Aborted라 다음 실행을 요청하지 않는다(UE) — 트리가 그 자리에 멈춘다.
TEST(BtScript_FailureResults) {
    Logs logs;
    ai_bt_test::TreeEnv failScene;
    ai_bt_test::TreeEnv idleScene;
    ai_bt_test::TreeEnv quitScene;
    REQUIRE(failScene.registered);
    REQUIRE(idleScene.registered);
    REQUIRE(quitScene.registered);
    ScriptTree failing(failScene, 1, FailingType, ScriptShape::Selector);
    ScriptTree idle(idleScene, 1, IdleType, ScriptShape::Selector);
    ScriptTree quitting(quitScene, 1, QuitterType, ScriptShape::Selector);
    REQUIRE(failing.ready);
    REQUIRE(idle.ready);
    REQUIRE(quitting.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle failBrain = world.ActorBrain();
    const ObjectHandle idleBrain = world.ActorBrain();
    const ObjectHandle quitBrain = world.ActorBrain();
    REQUIRE(world.StartTree(failBrain, failing.set));
    REQUIRE(world.StartTree(idleBrain, idle.set));
    REQUIRE(world.StartTree(quitBrain, quitting.set, BtExecutionMode::Looped));
    REQUIRE(world.RunUntil([&] {
        auto quits = world.ReadInt(world.NodeObject(quitBrain), QuitterRunsId);
        return NextRuns(failScene) == 1 && NextRuns(idleScene) == 1 && quits && quits.Value() == 1;
    }));
    CHECK(world.IntIs(world.NodeObject(failBrain), FailingRunsId, 1));
    CHECK(world.IntIs(world.NodeObject(idleBrain), IdleRunsId, 0));

    // Aborted는 다음 실행을 요청하지 않는다(UE RequestExecution(LastResult)는 Aborted·InProgress를
    // 거른다) — Looped여도 다시 시작하지 않고 Next도 돌지 않으며 트리는 멈춘 채 객체가 남는다.
    world.Frames(3);
    const ObjectHandle quitNode = world.NodeObject(quitBrain);
    CHECK(world.IntIs(quitNode, QuitterRunsId, 1));
    CHECK(NextRuns(quitScene) == 0);
    CHECK(world.Status(quitBrain, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.Alive(quitNode));
    CHECK(logs.Warnings() == 0);
}

// latent: 실행 뒤 실행 중으로 남고(실행 안에서 IsTaskExecuting 참) tick 셋째의 FinishExecute로
// 끝난다. 끝난 뒤 FinishExecute·FinishAbort는 Warning 뒤 무시다(AID84).
TEST(BtScript_LatentTickFinish) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, PatientType, ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil(
        [&] { return world.Status(brain, ScriptNodeName) == BtTaskStatus::Active; }));
    const ObjectHandle node = world.NodeObject(brain);
    CHECK(world.IntIs(node, PatientRunsId, 1));
    CHECK(world.IntIs(node, PatientSeenId, 1));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.IntIs(node, PatientTicksId, 3));
    CHECK(world.IntIs(node, PatientAbortsId, 0));

    CHECK(world.OnTask(node, [](BtScriptTask& task) noexcept {
        CHECK(!task.IsTaskExecuting());
        task.FinishExecute(true);
        task.FinishAbort();
    }));
    CHECK(logs.Contains(FinishOutsideText));
    CHECK(logs.Contains(FinishAbortOutsideText));
    CHECK(world.Status(brain, NextName) == BtTaskStatus::Active);
}

// 중단: 구현이 있으면 FinishAbort까지 중단 중이다(C++가 부른다 — ReceiveAbort 안 IsTaskAborting
// 참). 중단 안 FinishExecute는 바로 끝낸다(UE — 중단 결과 Succeeded). 중단 중 강제 정지는 객체를
// 파괴한다.
TEST(BtScript_AbortPaths) {
    Logs logs;
    ai_bt_test::TreeEnv patientScene;
    ai_bt_test::TreeEnv yieldScene;
    ai_bt_test::TreeEnv forcedScene;
    REQUIRE(patientScene.registered);
    REQUIRE(yieldScene.registered);
    REQUIRE(forcedScene.registered);
    ScriptTree patient(patientScene, 1, PatientType, ScriptShape::Sequence);
    ScriptTree yielding(yieldScene, 1, YieldingType, ScriptShape::Sequence);
    ScriptTree forced(forcedScene, 1, PatientType, ScriptShape::Sequence);
    REQUIRE(patient.ready);
    REQUIRE(yielding.ready);
    REQUIRE(forced.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    const ObjectHandle other = world.ActorBrain();
    const ObjectHandle third = world.ActorBrain();
    REQUIRE(world.StartTree(brain, patient.set));
    REQUIRE(world.StartTree(other, yielding.set));
    REQUIRE(world.StartTree(third, forced.set));
    REQUIRE(world.RunUntil([&] {
        return world.Status(brain, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(other, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(third, ScriptNodeName) == BtTaskStatus::Active;
    }));

    // latent 중단 → FinishAbort.
    const ObjectHandle node = world.NodeObject(brain);
    world.StopTree(brain);
    CHECK(world.IntIs(node, PatientAbortsId, 1));
    CHECK(world.IntIs(node, PatientAbortSeenId, 1));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Aborting);
    CHECK(world.OnTask(node, [](BtScriptTask& task) noexcept {
        CHECK(task.IsTaskAborting());
        task.FinishAbort();
    }));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);

    // 기다리던 정지는 다음 tick이 마친다(UE bDeferredStopTree 대응 — requestedStop_).
    CHECK(world.NodeObjectCount(brain) == 1);
    world.Frames(1);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));

    // 중단 안 FinishExecute는 동기 결과라 정지가 그 자리에서 끝난다(객체도 파괴 — 필드는 읽을 수
    // 없다).
    const ObjectHandle yieldNode = world.NodeObject(other);
    world.StopTree(other);
    CHECK(world.Status(other, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.NodeObjectCount(other) == 0);
    CHECK(!world.Alive(yieldNode));
    CHECK(logs.Warnings() == 0);

    // 중단 중 강제 정지는 Warning 뒤 파괴한다.
    const ObjectHandle forcedNode = world.NodeObject(third);
    world.StopTree(third);
    CHECK(world.Status(third, ScriptNodeName) == BtTaskStatus::Aborting);
    world.StopTree(third, BtStopMode::Forced);
    CHECK(logs.Contains(ForcedStopText));
    CHECK(world.NodeObjectCount(third) == 0);
    CHECK(!world.Alive(forcedNode));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
}

// tick 간격: 기본(−1)은 매 frame 그 dt, 0.04 s는 첫 tick(지난 시간 interval + dt) 뒤 3 frame마다
// 3 frame의 지난 시간이다(UE FIntervalCountdown).
TEST(BtScript_TickInterval) {
    Logs logs;
    ai_bt_test::TreeEnv everyScene;
    ai_bt_test::TreeEnv spacedScene;
    REQUIRE(everyScene.registered);
    REQUIRE(spacedScene.registered);
    ScriptTree every(everyScene, 1, TickerType, ScriptShape::Sequence);
    ScriptTree spaced(spacedScene, 1, TickerType, ScriptShape::Sequence, TickEvery);
    REQUIRE(every.ready);
    REQUIRE(spaced.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle everyBrain = world.ActorBrain();
    const ObjectHandle spacedBrain = world.ActorBrain();
    REQUIRE(world.StartTree(everyBrain, every.set));
    REQUIRE(world.StartTree(spacedBrain, spaced.set));
    REQUIRE(world.RunUntil([&] {
        auto ticks = world.ReadInt(world.NodeObject(everyBrain), TickerTicksId);
        return ticks && ticks.Value() == 1;
    }));
    const ObjectHandle everyNode = world.NodeObject(everyBrain);
    const ObjectHandle spacedNode = world.NodeObject(spacedBrain);
    CHECK(world.IntIs(spacedNode, TickerTicksId, 1));
    CHECK(world.FloatNear(everyNode, TickerLastId, static_cast<float>(Frame)));
    CHECK(world.FloatNear(spacedNode, TickerLastId, TickEvery + static_cast<float>(Frame)));

    world.Frames(FramesAfterFirstTick);
    CHECK(world.IntIs(everyNode, TickerTicksId, 1 + FramesAfterFirstTick));
    CHECK(world.IntIs(spacedNode, TickerTicksId, 3));
    CHECK(world.FloatNear(spacedNode, TickerLastId, ThreeFrames));
    CHECK(logs.Warnings() == 0);
}

// AI 버전: 주인이 AiController면 AI 버전(실행·tick·중단), 일반 Actor면 일반 버전이다. AI 버전만
// 있고 주인이 일반 Actor면 아무것도 부르지 않고 실행 중으로 남으며 Warning 한 번이다(AID92).
TEST(BtScript_AiVersion) {
    Logs logs;
    ai_bt_test::TreeEnv smartScene;
    ai_bt_test::TreeEnv plainScene;
    ai_bt_test::TreeEnv onlyScene;
    ai_bt_test::TreeEnv latentScene;
    REQUIRE(smartScene.registered);
    REQUIRE(plainScene.registered);
    REQUIRE(onlyScene.registered);
    REQUIRE(latentScene.registered);
    ScriptTree smart(smartScene, 1, SmartType, ScriptShape::Sequence);
    ScriptTree plain(plainScene, 1, SmartType, ScriptShape::Sequence);
    ScriptTree only(onlyScene, 1, AiOnlyType, ScriptShape::Sequence);
    ScriptTree latent(latentScene, 1, AiLatentType, ScriptShape::Sequence);
    REQUIRE(smart.ready);
    REQUIRE(plain.ready);
    REQUIRE(only.ready);
    REQUIRE(latent.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle controllerBrain = world.ControllerBrain();
    const ObjectHandle actorBrain = world.ActorBrain();
    const ObjectHandle onlyBrain = world.ActorBrain();
    const ObjectHandle latentBrain = world.ControllerBrain();
    REQUIRE(!controllerBrain.IsNull());
    REQUIRE(!latentBrain.IsNull());
    REQUIRE(world.StartTree(controllerBrain, smart.set));
    REQUIRE(world.StartTree(actorBrain, plain.set));
    REQUIRE(world.StartTree(onlyBrain, only.set));
    REQUIRE(world.StartTree(latentBrain, latent.set));
    REQUIRE(world.RunUntil([&] {
        auto ticks = world.ReadInt(world.NodeObject(latentBrain), AiLatentTicksId);
        return NextRuns(smartScene) == 1 && NextRuns(plainScene) == 1 && ticks &&
               ticks.Value() >= 1;
    }));
    const ObjectHandle controllerNode = world.NodeObject(controllerBrain);
    const ObjectHandle actorNode = world.NodeObject(actorBrain);
    CHECK(world.IntIs(controllerNode, SmartAiId, 1));
    CHECK(world.IntIs(controllerNode, SmartPlainId, 0));
    CHECK(world.IntIs(actorNode, SmartAiId, 0));
    CHECK(world.IntIs(actorNode, SmartPlainId, 1));
    CHECK(world.OnTask(controllerNode, [](BtScriptTask& task) noexcept {
        CHECK(!task.OwnerController().Handle().IsNull());
    }));
    CHECK(world.OnTask(actorNode, [](BtScriptTask& task) noexcept {
        CHECK(task.OwnerController().Handle().IsNull());
        CHECK(!task.OwnerActor().Handle().IsNull());
    }));

    // AI 버전 tick·중단.
    const ObjectHandle latentNode = world.NodeObject(latentBrain);
    CHECK(world.IntIs(latentNode, AiLatentAiId, 1));
    CHECK(world.IntIs(latentNode, AiLatentPlainId, 0));
    world.StopTree(latentBrain);
    CHECK(world.IntIs(latentNode, AiLatentAbortsId, 1));
    CHECK(world.Status(latentBrain, ScriptNodeName) == BtTaskStatus::Aborting);
    CHECK(world.OnTask(latentNode, [](BtScriptTask& task) noexcept { task.FinishAbort(); }));
    world.Frames(1);
    CHECK(world.NodeObjectCount(latentBrain) == 0);

    world.Frames(3);
    CHECK(world.Status(onlyBrain, ScriptNodeName) == BtTaskStatus::Active);
    CHECK(world.IntIs(world.NodeObject(onlyBrain), AiOnlyAiId, 0));
    CHECK(logs.Contains(AiOnlyText));
    CHECK(logs.Warnings() == 1);
}

// 재정의 안 `base.ReceiveExecute`는 C++ 빈 본문을 부를 뿐이다 — 스크립트의 FinishExecute(true)가
// 결과다(AID98).
TEST(BtScript_BaseCallKeepsResult) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, BasedType, ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), BasedRunsId, 1));
    CHECK(logs.Warnings() == 0);
}

// 메시지로 끝내기: SetFinishOnMessageWithId는 그 요청 id만, SetFinishOnMessage는 아무 요청이다
// (UE RequestID −1).
TEST(BtScript_MessageFinish) {
    Logs logs;
    ai_bt_test::TreeEnv idScene;
    ai_bt_test::TreeEnv anyScene;
    REQUIRE(idScene.registered);
    REQUIRE(anyScene.registered);
    ScriptTree byId(idScene, 1, WaiterType, ScriptShape::Sequence);
    ScriptTree byName(anyScene, 1, WaiterType, ScriptShape::Sequence);
    REQUIRE(byId.ready);
    REQUIRE(byName.ready);
    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const Name done = world.Intern(MessageName);
    REQUIRE(!done.IsNone());
    const ObjectHandle idBrain = world.ActorBrain();
    const ObjectHandle anyBrain = world.ActorBrain();
    REQUIRE(world.StartTree(idBrain, byId.set));
    REQUIRE(world.StartTree(anyBrain, byName.set));
    REQUIRE(world.RunUntil([&] {
        return world.Status(idBrain, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(anyBrain, ScriptNodeName) == BtTaskStatus::Active;
    }));
    CHECK(world.IntIs(world.NodeObject(idBrain), WaiterRunsId, 1));
    CHECK(world.OnTask(world.NodeObject(idBrain), [&](BtScriptTask& task) noexcept {
        task.SetFinishOnMessageWithId(MessageName, WaitedRequest);
    }));
    CHECK(world.OnTask(world.NodeObject(anyBrain),
                       [](BtScriptTask& task) noexcept { task.SetFinishOnMessage(MessageName); }));

    // 다른 요청 id는 끝내지 않는다.
    SendAiMessage(*world.world, idBrain,
                  AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(OtherRequest)));
    SendAiMessage(*world.world, anyBrain,
                  AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(AnyRequest)));
    world.Frames(2);
    CHECK(world.Status(idBrain, ScriptNodeName) == BtTaskStatus::Active);
    CHECK(NextRuns(anyScene) == 1);

    SendAiMessage(*world.world, idBrain,
                  AiMessage(done, ObjectHandle{},
                            AiRequestId::FromValue(static_cast<uint32>(WaitedRequest))));
    REQUIRE(world.RunUntil([&] { return NextRuns(idScene) == 1; }));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 하위 트리: 내릴 때 보관하고 다시 들어가면 같은 객체를 되살린다(필드 유지·문맥 다시 채움 — 자기
// instance로 IsTaskExecuting 참). 정지는 한 번만 파괴한다(보관 사본 정리 — AID96).
TEST(BtScript_SubtreeKeepsObject) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Run(→ Sub)] — Looped. Sub: SubRoot(sequence) [Script(Looper), Hold].
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub);
    const ObjectHandle script = scene.Node<BtTaskScriptNode>(sub, ScriptNodeName);
    REQUIRE(!script.IsNull());
    scene.Get<BtTaskScriptNode>(script)->scriptClass = ClassRef<BtScriptTask>(LooperType);
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, script));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, HoldName, ai_fixture::TestNotifyTick)));
    scene.control.For(HoldName).result = BtNodeResult::InProgress;
    scene.control.For(HoldName).finishOnTick = true;
    auto built = scene.Build(main);
    REQUIRE(built);

    ScriptBtWorld world;
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::Looped));
    REQUIRE(world.RunUntil([&] { return !world.NodeObject(brain).IsNull(); }));
    const ObjectHandle node = world.NodeObject(brain);
    REQUIRE(world.RunUntil([&] {
        auto runs = world.ReadInt(node, LooperRunsId);
        return runs && runs.Value() >= SubtreeEntries;
    }));
    CHECK(world.NodeObject(brain) == node);
    CHECK(world.NodeObjectCount(brain) == 1);
    auto runs = world.ReadInt(node, LooperRunsId);
    REQUIRE(runs);
    CHECK(world.IntIs(node, LooperSeenId, runs.Value()));

    // Hold가 멈추면 하위 트리가 stack에 남는다 — 정지가 파괴한다.
    scene.control.For(HoldName).finishOnTick = false;
    world.Frames(SettleFrames);
    CHECK(world.StackSize(brain) == 2);
    world.StopTree(brain);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 만들기 실패: 등록되지 않은 클래스와 스크립트 session이 없는 World는 Error 뒤 task 실패다(AID91).
TEST(BtScript_CreateFailureFails) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    ai_bt_test::TreeEnv bareScene;
    REQUIRE(scene.registered);
    REQUIRE(bareScene.registered);
    ScriptTree missing(scene, 1, MissingType, ScriptShape::Selector);
    ScriptTree quick(bareScene, 1, QuickType, ScriptShape::Selector);
    REQUIRE(missing.ready);
    REQUIRE(quick.ready);
    ScriptBtWorld world;
    ScriptBtWorld bare;
    REQUIRE(world.prepared);
    REQUIRE(bare.prepared);
    REQUIRE(world.Start());
    REQUIRE(bare.Start(false));

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, missing.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(logs.Contains(CreateFailedText));
    CHECK(logs.Errors() == 1);

    const ObjectHandle bareBrain = bare.ActorBrain();
    REQUIRE(bare.StartTree(bareBrain, quick.set));
    REQUIRE(bare.RunUntil([&] { return NextRuns(bareScene) == 1; }));
    CHECK(bare.NodeObjectCount(bareBrain) == 0);
    CHECK(logs.Errors() == 2);
}

} // namespace bt_script_node_tests_file
