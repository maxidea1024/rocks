#include "../../AssetRuntime/Tests/ManagerTestSupport.h"

#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <InputActions/InputActionsModule.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <Object/PropertyPath.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptInput/ScriptInputBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptInputSystem.generated.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/World.h>

// 입력 context 유지 자원 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.13절 c4b-D7 —
// EI5c4b2): 쿠킹한 InputContext 패키지 둘(`/Game/P1`·`/Game/P2`)을 AssetManager에 올리고, 스크립트
// component가 `Input.StartContext(Asset(...), priority)`로 자기 플레이어 PlayerController에
// 컨텍스트를 넣는다. 필드 보관은 덮어쓰기·component 파괴에서, 지역 보관은 블록 끝에서 빠진다. 조종
// Pawn의 component는 그 컨트롤러에 넣는다. 플레이어 없음·priority 범위 밖·상주 아닌 에셋은 null과
// Warning이고, 컨트롤러가 먼저 끝난 뒤의 해제는 조용하다. 에셋 bridge 없는 입력 bridge는 링크
// 사유로 거부된다.
using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_input_context_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 장면 패키지 id다(경로 /Game/P<id>). Menu는 시험이 요청하지 않으면 상주가 아니다.
constexpr uint64 Cinematic = 1;
constexpr uint64 Menu = 2;

// `Input.StartContext`는 ScriptInputStartContextFunctionId, `InputContextHold`는
// ScriptInputContextHoldTypeId로 선언한다.
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "InputContext", "id": @{InputContext}, "kind": "asset" },
{ "name": "InputContextHold", "id": "0000000053494e50000000484f4c4401", "kind": "object", "held": true },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "events": [
  { "name": "GameStarted", "id": @{ScriptWorldContext.gameStarted} } ] },
{ "name": "InputSystem", "id": @{ScriptInputSystem}, "kind": "object", "functions": [
  { "name": "StartContext", "id": "0000000053494e500000005354435801", "parameters": [ { "name": "context", "type": "InputContext" }, { "name": "priority", "type": "int" } ], "returns": "InputContextHold?", "effects": [ "acquire" ] } ] }
] })";

// Holder는 Enable에서 P1을 priority 5로 쥐고(SL 7.1절 — 획득은 Tick 계열에서 할 수 없다), Drop이
// 1이면 Tick에서 놓는다. Wide는 priority가 int32 밖, Absent는 상주 아닌 P2다. Scoped는
// GameStarted에서 지역으로 쥐고 두 번 기다린 뒤 블록을 끝낸다.
constexpr StringView Program = R"(class Holder : ScriptableComponent {
    var Drop: int = 0;
    var Starts: int = 0;
    var Hold: InputContextHold? = null;

    on Enable() {
        Hold = Input.StartContext(Asset("/Game/P1"), 5);
        Starts += 1;
    }

    on Tick() {
        if (Drop == 1) {
            Hold = null;
            Drop = 0;
        }
    }
}

class Wide : ScriptableComponent {
    var Hold: InputContextHold? = null;

    on Enable() {
        Hold = Input.StartContext(Asset("/Game/P1"), 3000000000);
    }
}

class Absent : ScriptableComponent {
    var Hold: InputContextHold? = null;

    on Enable() {
        Hold = Input.StartContext(Asset("/Game/P2"), 0);
    }
}

class Scoped : ScriptableComponent {
    var Step: int = 0;

    @skipWhileBusy
    on World.GameStarted() {
        let ctx = Input.StartContext(Asset("/Game/P1"), 7);
        Step = 1;
        await NextTick();
        Step = 2;
        await NextTick();
        Step = 3;
    }
}
)";

constexpr TypeId HolderType{0, 0xd01};
constexpr Guid HolderDropId{0, 0xd11};
constexpr Guid HolderStartsId{0, 0xd12};
constexpr TypeId ScopedType{0, 0xd02};
constexpr Guid ScopedStepId{0, 0xd21};
constexpr TypeId WideType{0, 0xd03};
constexpr TypeId AbsentType{0, 0xd04};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Drop", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Starts", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Hold", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Scoped", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Scoped.Step", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Wide", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Wide.Hold", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Absent", "id": "00000000000000000000000000000d04", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Absent.Hold", "id": "00000000000000000000000000000d41", "aliases": [], "retired": false }
] })json";

constexpr StringView Package = R"({ name: "Game", sparks: 1, profile: "full" })";

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 쿠킹 InputContext 둘·AssetManager·bridge 둘·session과 게임 World 한 벌이다. 소멸은 Shutdown →
// EndWorld → World 소멸(컨트롤러가 쥔 lease를 놓는다) → session 닫기 → bridge → AssetManager
// 순이다.
struct Scene {
    explicit Scene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), rig(sceneEnv), cinematic(sceneEnv.allocator), menu(sceneEnv.allocator),
          schema(sceneEnv.allocator), compiled(sceneEnv.allocator), session(sceneEnv.allocator),
          reason(sceneEnv.allocator) {
    }

    ~Scene() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        inputBridge.Reset();
        assetBridge.Reset();
    }

    // source Registry에 빈 InputContext의 쿠킹 패키지를 만들어 byte로 쓴다.
    bool WriteContext(uint64 id, Array<uint8>& out) noexcept {
        ObjectRegistry& source = *env.source;
        auto made = NewPackage(source, source.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle asset = Make<input::InputContext>(
            source, TypeIdOf<input::InputContext>(), made.Value().Handle(), "");
        if (asset.IsNull()) {
            return false;
        }

        Array<uint8> bytes = Write(env.allocator, source, made.Value().Handle(), CookedOptions());
        return !bytes.IsEmpty() && out.TryAppend(bytes.View());
    }

    // 컨텍스트 둘을 쿠킹해 AssetManager를 띄우고 컴파일한 모듈을 session에 더한다. withAssets가
    // 거짓이면 입력 bridge에 에셋 bridge를 주지 않는다.
    bool Prepare(bool withAssets = true) noexcept {
        if (!env.Ready() || !RegisterGameplayTypes(env.modules) ||
            !RegisterScriptWorldTypes(env.modules) ||
            !input::RegisterInputActionsTypes(env.modules)) {
            return FailWith("register", "types");
        }

        if (!WriteContext(Cinematic, cinematic) || !WriteContext(Menu, menu)) {
            return FailWith("context", "cooked packages");
        }

        rig.scene.Add(Cinematic).cookedPackage = cinematic.View();
        rig.scene.Add(Menu).cookedPackage = menu.View();
        if (!rig.Cook() || !rig.Start()) {
            return FailWith("rig", "AssetManager");
        }

        auto assets = UniquePtr<ScriptAssetBridge>::TryMake(env.allocator, rig.manager.Get());
        auto input = UniquePtr<ScriptInputBridge>::TryMake(
            env.allocator, nullptr, withAssets ? assets.Value().Get() : nullptr);
        if (!assets || !input) {
            return FailWith("bridge", "allocation");
        }

        assetBridge = Move(assets.Value());
        inputBridge = Move(input.Value());
        const NamedTypeId named[] = {{"InputContext", TypeIdOf<input::InputContext>()},
                                     {"ScriptInputSystem", TypeIdOf<ScriptInputSystem>()}};
        if (!ExpandSchema(env.types, Span<const NamedTypeId>(named, 2), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest, Package);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        if (!session.AddExtension(assetBridge->Extension()) ||
            !session.AddExtension(inputBridge->Extension())) {
            return FailWith("extension", "bridges");
        }

        return true;
    }

    bool AddModule() noexcept {
        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // 게임 World를 만들어 초기화한다(BeginPlay는 하지 않는다).
    bool MakeWorld() noexcept {
        WorldDesc desc;
        desc.name = "InputContexts";
        desc.kind = WorldKind::Game;
        desc.context = {0x53494358ull, 1};
        desc.objects.names = &env.names;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        world = Move(made.Value());
        return world->Initialize() ? true : FailWith("world", "Initialize");
    }

    // Cinematic을 상주시킨다(하드 리터럴은 상주 에셋만 해석한다 — 25장 29.32절 c4-D4).
    bool Preload() noexcept {
        ticket = rig.Request(Cinematic);
        return rig.Settle() && rig.IsLoaded(Cinematic) ? true : FailWith("rig", "preload");
    }

    bool Tick() noexcept {
        return world->Tick(Frame) && rig.Settle() ? true : FailWith("frame", "Tick or Settle");
    }

    ObjectHandle Add(ObjectHandle actor, TypeId type) noexcept {
        auto added = world->AddComponent(actor, type);
        return added ? added.Value() : ObjectHandle{};
    }

    bool WriteInt(ObjectHandle object, Guid id, int64 number) noexcept {
        FieldValue value(env.allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{id};
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    int64 IntOf(ObjectHandle object, Guid id) noexcept {
        FieldValue value(env.allocator);
        const PathStep step{id};
        return PathRead(world->Objects(), world->Access(), object,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value)
                   ? value.signedInteger
                   : -1;
    }

    // component 활성을 바꾼다(Enable·Disable hook).
    bool Enable(ObjectHandle component, bool enabled) noexcept {
        auto changed = world->With<Component>(
            component, [enabled](Component& value) noexcept { return value.SetEnabled(enabled); });
        return changed ? true : FailWith("component", ErrorCodeName(changed.Error()));
    }

    // holder의 Hold를 다음 Tick에 놓게 한다.
    bool DropHold(ObjectHandle holder) noexcept {
        return WriteInt(holder, HolderDropId, 1) && Tick() && IntOf(holder, HolderDropId) == 0
                   ? true
                   : FailWith("holder", "Drop");
    }

    // controller의 평가기에 id 패키지 컨텍스트가 있는지다(빈 컨텍스트의 실효 id는 패키지
    // AssetId다).
    bool HasContext(ObjectHandle controller, uint64 id) noexcept {
        bool has = false;
        auto read =
            world->With<PlayerController>(controller, [&](PlayerController& player) noexcept {
                has = player.ActionInput().HasContext(FixedId(id).value);
            });
        return read && has;
    }

    AssetEnv& env;
    ManagerRig rig;
    Array<uint8> cinematic;
    Array<uint8> menu;
    LoadTicket ticket;
    UniquePtr<ScriptAssetBridge> assetBridge;
    UniquePtr<ScriptInputBridge> inputBridge;
    StringBuilder<8192> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
};

} // namespace

// 필드 보관(c4b-D3·D4): Enable에서 얻으면 자기 PlayerController에 컨텍스트가 있고, null을 넣으면
// 빠진다. 다시 켜면(Enable) 다시 얻고, 끄면(Disable) 빠진다.
TEST(ScriptInput_StartContextFieldHold) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto player = scene.world->SpawnActor<PlayerController>();
    REQUIRE(player);
    const ObjectHandle holder = scene.Add(player.Value(), HolderType);
    REQUIRE(!holder.IsNull());
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(holder, HolderStartsId) == 1);
    CHECK(scene.HasContext(player.Value(), Cinematic));
    CHECK(scene.inputBridge->ContextHoldCount() == 1);

    REQUIRE(scene.DropHold(holder));
    CHECK(!scene.HasContext(player.Value(), Cinematic));
    CHECK(scene.inputBridge->ContextHoldCount() == 0);

    REQUIRE(scene.Enable(holder, false));
    REQUIRE(scene.Enable(holder, true));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(holder, HolderStartsId) == 2);
    CHECK(scene.HasContext(player.Value(), Cinematic));
    REQUIRE(scene.Enable(holder, false));
    REQUIRE(scene.Tick());
    CHECK(!scene.HasContext(player.Value(), Cinematic));
    CHECK(scene.inputBridge->ContextHoldCount() == 0);
    CHECK(scene.inputBridge->ContextFailures() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 지역 보관(SL 7.1절 규칙 2): GameStarted handler의 지역 값은 두 번 기다리는 동안 컨텍스트를 두고,
// 블록이 끝나면 뺀다.
TEST(ScriptInput_StartContextScoped) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.Preload());
    auto player = scene.world->SpawnActor<PlayerController>();
    REQUIRE(player);
    const ObjectHandle scoped = scene.Add(player.Value(), ScopedType);
    REQUIRE(!scoped.IsNull());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(scoped, ScopedStepId) == 1);
    CHECK(scene.HasContext(player.Value(), Cinematic));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(scoped, ScopedStepId) == 2);
    CHECK(scene.HasContext(player.Value(), Cinematic));
    REQUIRE(scene.Tick());
    CHECK(scene.IntOf(scoped, ScopedStepId) == 3);
    CHECK(!scene.HasContext(player.Value(), Cinematic));
    CHECK(scene.inputBridge->ContextHoldCount() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 0);
}

// 조종 Pawn의 component는 그 PlayerController에 넣는다(c-D5 규칙). 칸은 얻을 때의 컨트롤러를
// 기억한다: UnPossess 뒤(조종 Pawn은 컨트롤러와 함께 파괴되므로 먼저 놓아 준다) 컨트롤러가 끝난
// 다음의 해제는 조용하다(c4b-D4).
TEST(ScriptInput_StartContextPossessedPawn) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto player = scene.world->SpawnActor<PlayerController>();
    auto pawn = scene.world->SpawnActor<Pawn>();
    REQUIRE(player);
    REQUIRE(pawn);
    REQUIRE(scene.world->With<Controller>(
        player.Value(), [&](Controller& value) noexcept { return value.Possess(pawn.Value()); }));
    const ObjectHandle holder = scene.Add(pawn.Value(), HolderType);
    REQUIRE(!holder.IsNull());
    REQUIRE(scene.Tick());
    CHECK(scene.HasContext(player.Value(), Cinematic));
    CHECK(scene.inputBridge->ContextHoldCount() == 1);

    REQUIRE(scene.world->With<Controller>(player.Value(),
                                          [](Controller& value) noexcept { value.UnPossess(); }));
    CHECK(scene.HasContext(player.Value(), Cinematic));
    REQUIRE(scene.world->DestroyActor(player.Value()));
    REQUIRE(scene.Tick());
    CHECK(scene.inputBridge->ContextHoldCount() == 1);
    REQUIRE(scene.DropHold(holder));
    CHECK(scene.inputBridge->ContextHoldCount() == 0);
    CHECK(scene.inputBridge->ContextFailures() == 0);
    CHECK(logs.Warnings() == 0);
}

// 획득 실패는 null과 원인 Warning이다(c4b-D3): 플레이어 없는 Actor, priority가 int32 밖, 상주 아닌
// 에셋(해석 Error는 에셋 bridge — Warning 셋과 Error 하나). 부른 쪽은 계속한다(fault 없음).
TEST(ScriptInput_StartContextFailures) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare());
    REQUIRE(scene.AddModule());
    REQUIRE(scene.MakeWorld());
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(scene.Preload());
    auto lonely = scene.world->SpawnActor<Actor>();
    REQUIRE(lonely);
    REQUIRE(!scene.Add(lonely.Value(), HolderType).IsNull());
    REQUIRE(scene.Tick());
    CHECK(scene.inputBridge->ContextFailures() == 1);
    CHECK(logs.Contains("the calling script instance has no player"));

    auto player = scene.world->SpawnActor<PlayerController>();
    REQUIRE(player);
    REQUIRE(!scene.Add(player.Value(), WideType).IsNull());
    REQUIRE(scene.Tick());
    CHECK(scene.inputBridge->ContextFailures() == 2);
    CHECK(logs.Contains("the priority is outside the 32-bit integer range"));
    REQUIRE(!scene.Add(player.Value(), AbsentType).IsNull());
    REQUIRE(scene.Tick());
    CHECK(scene.inputBridge->ContextFailures() == 3);
    CHECK(logs.Contains("the input context asset is not resident"));
    CHECK(logs.Contains("could not be used: the asset is not resident"));
    CHECK(!scene.HasContext(player.Value(), Cinematic));
    CHECK(!scene.HasContext(player.Value(), Menu));
    CHECK(scene.inputBridge->ContextHoldCount() == 0);
    CHECK(scene.session.Runtime()->Session().Faults().Size() == 0);
    CHECK(logs.Warnings() == 4);
}

// 에셋 bridge 없는 입력 bridge는 `Input.StartContext`를 쓰는 모듈의 링크를 사유와 함께 거부한다
// (c4b-D6).
TEST(ScriptInput_StartContextNeedsAssetBridge) {
    Logs logs;
    AssetEnv env;
    Scene scene(env);
    REQUIRE(scene.Prepare(false));
    REQUIRE(scene.MakeWorld());
    CHECK(!scene.session.AddModule(*scene.module, scene.reason));
    CHECK(scene.reason.View().Find("has no script asset bridge", StringComparison::CaseSensitive) !=
          StringView::NotFound);
}

} // namespace script_input_context_tests_file
