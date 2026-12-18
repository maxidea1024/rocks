#include "ScriptLevelPackageScene.h"

#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/Tests/RecordingRegeneration.h>
#include <World/LevelScript.h>

// Sparks 레벨 스크립트의 끝단 시험이다(Docs/Design/ScriptRuntime/42-LS3.ko.md 34.3절 ls3-D4·D5).
// 저작 host에 묶인 편집 World에서 Stage1(LevelScript 파생 Sparks 클래스)을 Level의 레벨 스크립트로
// 세우고 Gate 셋을 둔 뒤 저장 → 쿠킹 → 게임 World 로드한다. 기반 변경 reload(R3)가 넷을 다시
// 만들면 Stage1은 Gate가 깨어난 뒤에 깨어난다(LD8 — 재생성 묶음에서 레벨 스크립트가 마지막).
using namespace rocks;
using namespace rocks::test::script_level_package;
using rocks::test::script_world::Logs;
using rocks::test::script_world::RecordingRegeneration;

namespace script_level_script_tests_file {

namespace {

// Gate는 깨어날 때마다 Wakes를 센다(재생성은 값을 옮기므로 새 Gate의 Awake 뒤 2가 된다). Stage1은
// 깨어날 때 Target의 Wakes를 본다 — Gate보다 먼저 깨어나면 옮긴 값(1)을 본다.
constexpr StringView StageV1 = R"(class Gate : Actor {
    var Awoken: bool = false;
    var Started: bool = false;
    var Wakes: int = 0;

    on Awake() {
        Awoken = true;
        Wakes += 1;
    }

    on Start() {
        Started = true;
    }
}

class Stage1 : LevelScript {
    @edit var Target: Gate?;
    @edit var Second: Gate?;
    @edit var Third: Gate?;
    @save var Visits: int = 0;
    var SawAwake: bool = false;
    var SawStart: bool = false;
    var SawWakes: int = 0;

    on Awake() {
        SawAwake = Target?.Awoken ?? false;
        SawWakes = (Target?.Wakes ?? 0) + (Second?.Wakes ?? 0) + (Third?.Wakes ?? 0);
    }

    on Start() {
        SawStart = Target?.Started ?? false;
        Visits += 1;
    }
}
)";

// Gate·Stage1의 기반을 새 Sparks 클래스로 바꾼 판이다(R3 — 둘 다 재생성).
constexpr StringView StageRebased = R"(open class GateBase : Actor {
    var Tier: int = 1;
}

class Gate : GateBase {
    var Awoken: bool = false;
    var Started: bool = false;
    var Wakes: int = 0;

    on Awake() {
        Awoken = true;
        Wakes += 1;
    }

    on Start() {
        Started = true;
    }
}

open class StageBase : LevelScript {
    var Tier: int = 1;
}

class Stage1 : StageBase {
    @edit var Target: Gate?;
    @edit var Second: Gate?;
    @edit var Third: Gate?;
    @save var Visits: int = 0;
    var SawAwake: bool = false;
    var SawStart: bool = false;
    var SawWakes: int = 0;

    on Awake() {
        SawAwake = Target?.Awoken ?? false;
        SawWakes = (Target?.Wakes ?? 0) + (Second?.Wakes ?? 0) + (Third?.Wakes ?? 0);
    }

    on Start() {
        SawStart = Target?.Started ?? false;
        Visits += 1;
    }
}
)";

constexpr StringView StageManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Gate", "id": "00000000000000000000000000001d21", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Stage1", "id": "00000000000000000000000000001d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Awoken", "id": "00000000000000000000000000001d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Started", "id": "00000000000000000000000000001d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Wakes", "id": "00000000000000000000000000001d33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Target", "id": "00000000000000000000000000001d34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Second", "id": "00000000000000000000000000001d3b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Third", "id": "00000000000000000000000000001d3c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Visits", "id": "00000000000000000000000000001d35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawAwake", "id": "00000000000000000000000000001d36", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawStart", "id": "00000000000000000000000000001d37", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawWakes", "id": "00000000000000000000000000001d38", "aliases": [], "retired": false }
] })json";

constexpr StringView StageRebasedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Gate", "id": "00000000000000000000000000001d21", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Stage1", "id": "00000000000000000000000000001d22", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.GateBase", "id": "00000000000000000000000000001d23", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.StageBase", "id": "00000000000000000000000000001d24", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Awoken", "id": "00000000000000000000000000001d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Started", "id": "00000000000000000000000000001d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gate.Wakes", "id": "00000000000000000000000000001d33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Target", "id": "00000000000000000000000000001d34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Second", "id": "00000000000000000000000000001d3b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Third", "id": "00000000000000000000000000001d3c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.Visits", "id": "00000000000000000000000000001d35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawAwake", "id": "00000000000000000000000000001d36", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawStart", "id": "00000000000000000000000000001d37", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Stage1.SawWakes", "id": "00000000000000000000000000001d38", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.GateBase.Tier", "id": "00000000000000000000000000001d39", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.StageBase.Tier", "id": "00000000000000000000000000001d3a", "aliases": [], "retired": false }
] })json";

constexpr TypeId GateType{0, 0x1d21};
constexpr TypeId StageType{0, 0x1d22};
constexpr Guid GateWakesId{0, 0x1d33};
constexpr Guid StageTargetId{0, 0x1d34};
constexpr Guid StageSecondId{0, 0x1d3b};
constexpr Guid StageThirdId{0, 0x1d3c};
constexpr Guid StageVisitsId{0, 0x1d35};
constexpr Guid StageSawWakesId{0, 0x1d38};

// 저작이 쓰는 Visits다.
constexpr int64 AuthoredVisits = 4;
// 게임 World를 돌리는 프레임 수다(Start·reload 적용).
constexpr int GameFrames = 2;
// Stage1이 가리키는 Gate 수다(Target·Second·Third — 재생성 묶음의 순서가 어떻든 Stage1이
// 마지막이 아니면 어느 Gate는 Stage1보다 늦게 깨어난다).
constexpr int64 GateCount = 3;

// object의 Ref 필드에 target을 쓴다.
bool WriteRef(World& world, ObjectHandle object, Guid field, ObjectHandle target) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    const PathStep step{field};
    return PathWrite(world.Objects(), world.Access(), object,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value)
               .IsOk() ||
           FailWith("write", "reference");
}

// 형·Stage 프로그램·장면 한 벌이다(Sparks 레벨은 아직 비었다).
struct StageBench {
    explicit StageBench(const char* tag) noexcept
        : program(types, tag, StageV1, StageManifest, OtherV1), scene(types, tag), cook(types.env),
          rebased(types.env.allocator), noEngine(types.env.allocator) {
        ready = types.prepared && program.written && scene.Start() && cook.ready &&
                noEngine.TryAppend(scene.root.Root()).IsOk() &&
                noEngine.TryAppend("/no-engine").IsOk();
    }

    Allocator& Alloc() noexcept {
        return types.env.allocator;
    }

    // 저작 host의 편집 World에서 Stage1을 레벨 스크립트로 세우고 Gate 셋을 둔 뒤 Target·Second·
    // Third·Visits를 쓰고 저장한다.
    bool Author() noexcept {
        SparksAuthor author(scene, program.ListPath());
        if (!author.Open()) {
            return false;
        }

        World& world = *author.world;
        auto stage = world.SetLevelScript(author.levelHandle, ClassRef<LevelScript>(StageType));
        if (!stage) {
            return FailWith("author", ErrorCodeName(stage.Error()));
        }

        SpawnParams params;
        params.level = author.levelHandle;
        const Guid fields[GateCount] = {StageTargetId, StageSecondId, StageThirdId};
        for (int64 index = 0; index < GateCount; ++index) {
            auto gate = world.SpawnActor(GateType, params);
            if (!gate) {
                return FailWith("author", ErrorCodeName(gate.Error()));
            }

            gateEntities[index] = world.GetEntityId(gate.Value());
            if (!WriteRef(world, stage.Value(), fields[index], gate.Value())) {
                return false;
            }
        }

        stageEntity = world.GetEntityId(stage.Value());
        if (!WriteInt(world, stage.Value(), StageVisitsId, AuthoredVisits)) {
            return false;
        }

        auto saved = SaveLevel(Alloc(), *scene.set, scene.lock, world, author.levelHandle,
                               asset_test::FixedId(SparksLevelId));
        return saved.IsOk() || FailWith("author", ErrorCodeName(saved.Error()));
    }

    // Stage 프로그램으로 Sparks 레벨을 쿠킹한다.
    bool Cook(CookedLevel& out) noexcept {
        ScriptCookScripts scripts(Alloc());
        if (!scripts.Start(program.ListPath(), noEngine.View(), StringView(), types.env.types,
                           nullptr, scene.hooks)) {
            return FailWith("cook", "scripts");
        }

        cook.processor.SetScriptClassKeySource(scripts.KeySource());
        auto cooked = scene.Cook(cook.processor, SparksLevelId, out);
        cook.processor.SetScriptClassKeySource(nullptr);
        return cooked.IsOk() || FailWith("cook", ErrorCodeName(cooked.Error()));
    }

    // 목록 폴더에 기반 변경 판(Main)과 그대로인 Other를 쓴다(다음 ReloadProgram이 읽는다).
    bool WriteRebased() noexcept {
        const sparks::BytecodeModule* main =
            rebased.Build(types.schema.View(), StageRebased, "Main.spark", StageRebasedManifest);
        if (main == nullptr) {
            return FailWith("compile", rebased.FirstDiagnostic());
        }

        const sparks::BytecodeModule* other = program.otherCompiled.Module(0);
        const sparks::BytecodeModule* const modules[] = {main, other};
        return program.folder.WriteProgram(modules, {}) || FailWith("folder", "rebased");
    }

    PackageTypes types;
    PackageProgram program;
    PackageScene scene;
    PackageCook cook;
    Compiled rebased;
    StringBuilder<256> noEngine;
    Guid gateEntities[GateCount]{};
    Guid stageEntity{};
    bool ready = false;
};

} // namespace

// 기반 변경 reload가 Gate 셋·Stage1을 함께 다시 만들면 Stage1(레벨 스크립트)은 묶음의 마지막에
// 깨어나 새 Gate 모두의 Awake 뒤 값(Wakes 2씩 — 합 6)을 본다(ls3-D4). World 처리기의 판정은 새
// Stage1만 참이다(기록 처리기로 본다 — 묶음 순서와 관계없다). 두 번 돌기 자체의 순서 보장은
// ScriptWorld_RegenerationFinishesMarkedLast가 본다(이 장면의 묶음 순서는 정하지 않는다).
TEST(ScriptReload_LevelScriptFinishesLast) {
    Logs logs;
    StageBench bench("finishes-last");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    CookedLevel cooked(bench.Alloc());
    REQUIRE(bench.Cook(cooked));
    OpenedHost game(bench.Alloc(), bench.program.ListPath());
    REQUIRE(game.ready);
    {
        GameLoad load(bench.types.env);
        REQUIRE(load.Start(cooked, &game.host));
        REQUIRE(load.world->BeginPlay());
        LoadRecord record;
        REQUIRE(load.Load(record));
        REQUIRE(record.error == ErrorCode::None);
        World& world = *load.world;
        const ObjectHandle stage = world.GetLevelScript(record.level.Level());
        const ObjectHandle gate = world.FindActorByEntityId(bench.gateEntities[0]);
        REQUIRE(!stage.IsNull());
        REQUIRE(!gate.IsNull());
        CHECK(world.GetEntityId(stage) == bench.stageEntity);
        CHECK(ReadInt(world, gate, GateWakesId) == 1);
        CHECK(ReadInt(world, stage, StageSawWakesId) == GateCount); // 로드도 Gate 뒤(LD8)
        for (int frame = 0; frame < GameFrames; ++frame) {
            REQUIRE(world.Tick(SceneTimeStep.fixedStepSeconds));
        }

        ObjectHandle oldGates[GateCount];
        for (int64 index = 0; index < GateCount; ++index) {
            oldGates[index] = world.FindActorByEntityId(bench.gateEntities[index]);
            REQUIRE(!oldGates[index].IsNull());
        }

        ScriptRuntime* const runtime = game.host.Session().Runtime();
        REQUIRE(runtime != nullptr);
        REQUIRE(runtime->RegenerationHandler() != nullptr);
        RecordingRegeneration recording(bench.Alloc(), *runtime->RegenerationHandler());
        runtime->SetRegenerationHandler(&recording);
        bool reloaded = bench.WriteRebased() && game.host.ReloadProgram();
        for (int frame = 0; reloaded && frame < GameFrames; ++frame) {
            reloaded = static_cast<bool>(world.Tick(SceneTimeStep.fixedStepSeconds));
        }

        runtime->SetRegenerationHandler(&recording.Inner());
        REQUIRE(reloaded);
        game.host.Collect();
        const ObjectHandle freshStage = world.GetLevelScript(record.level.Level());
        REQUIRE(!freshStage.IsNull());
        CHECK(freshStage != stage);
        for (int64 index = 0; index < GateCount; ++index) {
            const ObjectHandle freshGate = world.FindActorByEntityId(bench.gateEntities[index]);
            REQUIRE(!freshGate.IsNull());
            CHECK(freshGate != oldGates[index]);
            CHECK(ReadInt(world, freshGate, GateWakesId) == 2); // 옮긴 1 + 새 Awake
        }

        CHECK(ReadInt(world, freshStage, StageSawWakesId) == 2 * GateCount);
        CHECK(ReadInt(world, freshStage, StageVisitsId) == AuthoredVisits + 2); // 두 생명의 Start

        // World 판정은 새 Stage1만 참이고 Stage1이 마지막에 끝났다.
        REQUIRE(recording.Asked().Size() == GateCount + 1);
        for (usize index = 0; index < recording.Asked().Size(); ++index) {
            CHECK(recording.Answers()[index] == (recording.Asked()[index] == freshStage));
        }

        REQUIRE(recording.Finished().Size() == GateCount + 1);
        CHECK(recording.Finished()[GateCount] == freshStage);
    }

    CHECK(logs.Warnings() == 0);
}

} // namespace script_level_script_tests_file
