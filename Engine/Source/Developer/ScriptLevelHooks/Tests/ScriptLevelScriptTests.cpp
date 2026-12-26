#include "ScriptLevelPackageScene.h"

#include <Projects/ProjectPluginSet.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/RecordingRegeneration.h>
#include <SparksVm/VmSession.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.h>

// Sparks 레벨 스크립트의 끝단 시험이다(Docs/Design/ScriptRuntime/42-LS3.ko.md 34.3절 ls3-D4·D5).
// 저작 host에 묶인 편집 World에서 Stage1(LevelScript 파생 Sparks 클래스)을 Level의 레벨 스크립트로
// 세우고 Gate를 둔 뒤 저장 → 쿠킹 → 게임 World 로드한다: 로드·내림·재생성 순서(LD8 — 깨어날 때는
// 레벨 스크립트가 마지막, 내릴 때는 처음), cookKey, 스크립트의 레벨 스크립트 파괴 요청 보고.
using namespace rocks;
using namespace rocks::test::script_level_package;
using rocks::test::script_world::Logs;
using rocks::test::script_world::RecordingRegeneration;

namespace script_level_script_tests_file {

namespace {

// Trail은 Disable 순서를 적는 World 범위 service다(스크립트 Log.*는 아직 엔진 로그로 가지 않는다 —
// 12-EI3b2). Gate는 깨어날 때마다 Wakes를 센다(재생성은 값을 옮기므로 새 Gate의 Awake 뒤 2가 된다).
// Stage1은 깨어날 때 세 Gate의 Wakes 합을 본다 — 어느 Gate보다 먼저 깨어나면 합이 작다. Breaker는
// 한 Tick에 두 위치에서 Victim(레벨 스크립트)의 파괴를 요청한다(위치별 보고 시험만 레벨에 둔다).
constexpr StringView StageV1 = R"(class Trail : WorldService {
    var Order: int = 0;

    fn Note(code: int) {
        Order = Order * 10 + code;
    }
}

class Gate : Actor {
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

    on Disable() {
        World.Service<Trail>().Note(2);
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

    on Disable() {
        World.Service<Trail>().Note(1);
    }
}

class Breaker : Actor {
    @edit var Victim: Stage1?;

    on Tick() {
        Victim?.RequestDestroy();
        Victim?.RequestDestroy();
    }
}
)";

// Gate·Stage1의 기반을 새 Sparks 클래스로 바꾼 판이다(R3 — 둘 다 재생성).
constexpr StringView StageRebased = R"(class Trail : WorldService {
    var Order: int = 0;

    fn Note(code: int) {
        Order = Order * 10 + code;
    }
}

open class GateBase : Actor {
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

    on Disable() {
        World.Service<Trail>().Note(2);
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

    on Disable() {
        World.Service<Trail>().Note(1);
    }
}

class Breaker : Actor {
    @edit var Victim: Stage1?;

    on Tick() {
        Victim?.RequestDestroy();
        Victim?.RequestDestroy();
    }
}
)";

// cookKey 시험에서 StageV1의 Visits 줄 자리에 넣는 줄 조각이다(초기값만 바꾼 Main — 배치 Actor
// 없는 레벨).
constexpr StringView VisitsLineV2 = R"(    @save var Visits: int = 1;
)";

constexpr StringView StageManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Gate", "id": "00000000000000000000000000001d21", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Trail", "id": "00000000000000000000000000001d25", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Breaker", "id": "00000000000000000000000000001d26", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Trail.Order", "id": "00000000000000000000000000001d3d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Breaker.Victim", "id": "00000000000000000000000000001d3e", "aliases": [], "retired": false },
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
{ "kind": "type", "name": "Game/Main.Trail", "id": "00000000000000000000000000001d25", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Breaker", "id": "00000000000000000000000000001d26", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Trail.Order", "id": "00000000000000000000000000001d3d", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Breaker.Victim", "id": "00000000000000000000000000001d3e", "aliases": [], "retired": false },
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
constexpr TypeId BreakerType{0, 0x1d26};
constexpr Guid TrailOrderId{0, 0x1d3d};
constexpr Guid BreakerVictimId{0, 0x1d3e};
constexpr Guid StageSawAwakeId{0, 0x1d36};
constexpr Guid StageSawStartId{0, 0x1d37};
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
// Stage1보다 먼저 저작하는 Gate 수다. Level 목록은 [Gate, Stage1, Gate, Gate]가 되어 LD8 처리가
// 없으면 로드(SawWakes)와 내림(Trail Order) 둘 다 어긋난다(LS3c 리뷰 S1).
constexpr int64 GatesBeforeStage = 1;
// Trail이 들어간 패키지 manifest다.
constexpr StringView StagePackage =
    R"({ name: "Game", sparks: 1, profile: "full", services: ["Main.Trail"] })";
// 레벨을 내린 뒤 Trail Order다: Stage1(1)이 Gate 셋(2)보다 먼저다(LD8).
constexpr int64 UnloadOrder = 1222;
// Breaker를 돌리는 프레임 수(곧 위치마다 거부 수)다.
constexpr int BreakerFrames = 3;
// 위치별 보고 Warning에 든 글이다(ScriptHost::OnIgnored — 엔진 함수 이름과 거부 문장).
constexpr StringView IgnoredText = "RequestDestroy tried to destroy level script";
// 위치별 보고 Warning의 앞부분이다(Sparks 함수 이름과 모듈 경로 — "Breaker.on Tick", "Main").
constexpr StringView IgnoredSiteHead = "Breaker.on Tick in Sparks module Main at ";
// ScriptHost가 레벨 스크립트 파괴 거부에 쓰는 VM 무시 이유 번호다(ScriptIgnoredReason).
constexpr uint32 LevelScriptDestroyReason = 1;

// object의 Ref 필드 값이다(읽지 못하면 null).
ObjectHandle ReadRef(World& world, ObjectHandle object, Guid field) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    const PathStep step{field};
    auto read = PathRead(world.Objects(), world.Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    return read ? value.reference : ObjectHandle{};
}

// object의 bool 필드 값이다(읽지 못하면 거짓).
bool ReadBool(World& world, ObjectHandle object, Guid field) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    const PathStep step{field};
    auto read = PathRead(world.Objects(), world.Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    return read && value.boolean;
}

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
        : program(types, tag, StageV1, StageManifest, OtherV1, StagePackage), scene(types, tag),
          cook(types.env), rebased(types.env.allocator), noEngine(types.env.allocator) {
        ready = types.prepared && program.written && scene.Start() && cook.ready &&
                noEngine.TryAppend(scene.root.Root()).IsOk() &&
                noEngine.TryAppend("/no-engine").IsOk();
    }

    Allocator& Alloc() noexcept {
        return types.env.allocator;
    }

    // 저작 host의 편집 World에 Gate gates개(최대 셋)와 레벨 스크립트 Stage1을 섞어 두고(Gate
    // GatesBeforeStage개 → Stage1 → 나머지 Gate) Target·Second·Third·Visits를 쓰고 저장한다.
    // breaker면 Victim이 Stage1인 Breaker도 둔다.
    bool Author(int64 gates = GateCount, bool breaker = false) noexcept {
        SparksAuthor author(scene, program.ListPath());
        if (!author.Open()) {
            return false;
        }

        World& world = *author.world;
        SpawnParams params;
        params.level = author.levelHandle;
        ObjectHandle made[GateCount]{};
        const auto spawnGates = [&](int64 from, int64 to) noexcept {
            for (int64 index = from; index < to; ++index) {
                auto gate = world.SpawnActor(GateType, params);
                if (!gate) {
                    return FailWith("author", ErrorCodeName(gate.Error()));
                }

                made[index] = gate.Value();
                gateEntities[index] = world.GetEntityId(gate.Value());
            }

            return true;
        };

        const int64 before = gates < GatesBeforeStage ? gates : GatesBeforeStage;
        if (!spawnGates(0, before)) {
            return false;
        }

        auto stage = world.SetLevelScript(author.levelHandle, ClassRef<LevelScript>(StageType));
        if (!stage) {
            return FailWith("author", ErrorCodeName(stage.Error()));
        }

        if (!spawnGates(before, gates)) {
            return false;
        }

        const Guid fields[GateCount] = {StageTargetId, StageSecondId, StageThirdId};
        for (int64 index = 0; index < gates; ++index) {
            if (!WriteRef(world, stage.Value(), fields[index], made[index])) {
                return false;
            }
        }

        stageEntity = world.GetEntityId(stage.Value());
        if (!WriteInt(world, stage.Value(), StageVisitsId, AuthoredVisits)) {
            return false;
        }

        if (breaker) {
            auto made = world.SpawnActor(BreakerType, params);
            if (!made) {
                return FailWith("author", ErrorCodeName(made.Error()));
            }

            if (!WriteRef(world, made.Value(), BreakerVictimId, stage.Value())) {
                return false;
            }
        }

        auto saved = SaveLevel(Alloc(), *scene.set, scene.lock, world, author.levelHandle,
                               asset_test::FixedId(SparksLevelId));
        return saved.IsOk() || FailWith("author", ErrorCodeName(saved.Error()));
    }

    // Stage 프로그램으로 Sparks 레벨을 쿠킹한다.
    bool Cook(CookedLevel& out) noexcept {
        ScriptCookScripts scripts(Alloc());
        if (!scripts.Start(program.ListPath(), noEngine.View(), StringView(), ProjectPluginSet(),
                           scene.project.index, types.env.types, nullptr)) {
            return FailWith("cook", "scripts");
        }

        cook.processor.SetScriptClassCookSource(scripts.KeySource());
        auto cooked = scene.Cook(cook.processor, SparksLevelId, out);
        cook.processor.SetScriptClassCookSource(nullptr);
        return cooked.IsOk() || FailWith("cook", ErrorCodeName(cooked.Error()));
    }

    // listPath 프로그램의 키 공급으로 Sparks 레벨의 cookKey digest를 out에 둔다.
    bool KeyWith(StringView listPath, ContentHash& out) noexcept {
        ScriptCookScripts scripts(Alloc());
        if (!scripts.Start(listPath, noEngine.View(), StringView(), ProjectPluginSet(),
                           scene.project.index, types.env.types, nullptr) ||
            scripts.KeySource() == nullptr) {
            return FailWith("keys", "cook scripts");
        }

        cook.processor.SetScriptClassCookSource(scripts.KeySource());
        auto key = scene.DerivedKey(cook.processor, SparksLevelId);
        cook.processor.SetScriptClassCookSource(nullptr);
        if (!key) {
            return FailWith("keys", ErrorCodeName(key.Error()));
        }

        out = key.Value();
        return true;
    }

    // 목록 폴더에 기반 변경 판(Main)과 그대로인 Other를 쓴다(다음 ReloadProgram이 읽는다).
    bool WriteRebased() noexcept {
        const sparks::BytecodeModule* main = rebased.Build(
            types.schema.View(), StageRebased, "Main.spark", StageRebasedManifest, StagePackage);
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

// world의 Trail service Order다(없으면 -1).
int64 TrailOrder(World& world) noexcept {
    ScriptWorldSubsystem* subsystem = world.GetSubsystem<ScriptWorldSubsystem>();
    if (subsystem == nullptr || subsystem->ServiceCount() != 1) {
        return -1;
    }

    return ReadInt(world, subsystem->Service(0), TrailOrderId);
}

// 쿠킹한 Stage 레벨을 게임 World에 로드한 장면이다(시험 본문이 World를 돌린다). 멤버는 거꾸로
// 사라지므로 record(LoadedLevel)가 load(World)·game보다 먼저 정리된다 — 시험이 record.level을
// 옮겨 내려도 그 뒤 World는 아직 있다.
struct LoadedStage {
    explicit LoadedStage(StageBench& bench) noexcept
        : cooked(bench.Alloc()), game(bench.Alloc(), bench.program.ListPath()),
          load(bench.types.env) {
        ready = bench.Cook(cooked) && game.ready && load.Start(cooked, &game.host) &&
                load.world->BeginPlay() && load.Load(record) &&
                (record.error == ErrorCode::None || FailWith("load", ErrorCodeName(record.error)));
    }

    bool Tick(int frames) noexcept {
        for (int frame = 0; frame < frames; ++frame) {
            if (!load.world->Tick(SceneTimeStep.fixedStepSeconds)) {
                return FailWith("game", "tick");
            }
        }

        return true;
    }

    CookedLevel cooked;
    OpenedHost game;
    GameLoad load;
    LoadRecord record;
    bool ready = false;
};

} // namespace

// 저장 → 쿠킹 → 게임 World 로드: Level의 레벨 스크립트가 저작한 Stage1이고 저장 필드(Visits)와
// 같은 Level 참조(Target·Second·Third)가 그대로다. Stage1은 배치 Gate가 깨어난 뒤에 깨어나고(LD8 —
// SawWakes 3) 다음 프레임에 Start가 돈다.
TEST(ScriptLevelScript_SaveCookLoad) {
    Logs logs;
    StageBench bench("ls-save-cook-load");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    LoadedStage loaded(bench);
    REQUIRE(loaded.ready);
    World& world = *loaded.load.world;
    CHECK(loaded.record.level.SkippedObjects() == 0);
    CHECK(loaded.record.level.FailedActors() == 0);
    const ObjectHandle stage = world.GetLevelScript(loaded.record.level.Level());
    REQUIRE(!stage.IsNull());
    CHECK(world.GetEntityId(stage) == bench.stageEntity);
    // LevelScript 파생은 기본 뿌리를 받지 않는다(NoDefaultRoot — ScriptRuntime 08장 f9-D2).
    auto root =
        world.With<Actor>(stage, [](Actor& value) noexcept { return value.RootComponent(); });
    CHECK(root && root.Value().IsNull());
    const Guid fields[GateCount] = {StageTargetId, StageSecondId, StageThirdId};
    for (int64 index = 0; index < GateCount; ++index) {
        const ObjectHandle gate = world.FindActorByEntityId(bench.gateEntities[index]);
        REQUIRE(!gate.IsNull());
        CHECK(ReadRef(world, stage, fields[index]) == gate);
    }

    CHECK(ReadInt(world, stage, StageVisitsId) == AuthoredVisits);
    CHECK(ReadBool(world, stage, StageSawAwakeId));
    CHECK(ReadInt(world, stage, StageSawWakesId) == GateCount);
    CHECK(!ReadBool(world, stage, StageSawStartId));

    REQUIRE(loaded.Tick(GameFrames));
    CHECK(ReadBool(world, stage, StageSawStartId));
    CHECK(ReadInt(world, stage, StageVisitsId) == AuthoredVisits + 1);
    CHECK(logs.Warnings() == 0);
}

// 로드한 Level을 내리면 레벨 스크립트의 Disable이 배치 Actor보다 먼저 돈다(LD8 — Trail Order
// 1222). Level·Stage1·Gate는 회수된다.
TEST(ScriptLevelScript_UnloadOrder) {
    Logs logs;
    StageBench bench("ls-unload-order");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author());
    LoadedStage loaded(bench);
    REQUIRE(loaded.ready);
    World& world = *loaded.load.world;
    REQUIRE(loaded.Tick(GameFrames));
    CHECK(TrailOrder(world) == 0);
    const ObjectHandle level = loaded.record.level.Level();
    const ObjectHandle stage = world.GetLevelScript(level);
    REQUIRE(!stage.IsNull());
    ObjectHandle gates[GateCount]{};
    for (int64 index = 0; index < GateCount; ++index) {
        gates[index] = world.FindActorByEntityId(bench.gateEntities[index]);
        REQUIRE(!gates[index].IsNull());
    }

    // UnloadLevel은 World::DestroyLevel을 부른다.
    REQUIRE(loaded.load.loader->UnloadLevel(Move(loaded.record.level)));
    REQUIRE(loaded.Tick(GameFrames));
    loaded.game.host.Collect();
    CHECK(TrailOrder(world) == UnloadOrder);
    CHECK(!world.HasLevel(level));
    CHECK(!world.HasActor(stage));
    for (const ObjectHandle gate : gates) {
        CHECK(!world.HasActor(gate));
    }

    CHECK(logs.Warnings() == 0);
}

// 배치 Actor 없이 Stage1만 둔 레벨도 레벨 스크립트 클래스의 모듈이 cookKey에 든다(LevelPackage
// LP8b2 "LevelScript 파생 키"): Main만 바꾼 프로그램에서 바뀌고, 다른 폴더의 같은 프로그램·Other만
// 바꾼 프로그램에서는 그대로이며 키 공급 없음과 다르다.
TEST(ScriptLevelScript_ClassModuleEntersCookKey) {
    Logs logs;
    StageBench bench("ls-class-key");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author(0));
    // StageV1에서 Stage1 Visits 줄만 VisitsLineV2로 바꾼 Main이다.
    constexpr StringView VisitsLine = "    @save var Visits: int = 0;\n";
    const usize visitsAt = StageV1.Find(VisitsLine, StringComparison::CaseSensitive);
    REQUIRE(visitsAt != StringView::NotFound);
    const usize restAt = visitsAt + VisitsLine.ByteCount();
    StringBuilder<2048> changedMain(bench.Alloc());
    changedMain.Append(StageV1.SliceBytes(0, visitsAt))
        .Append(VisitsLineV2)
        .Append(StageV1.SliceBytes(restAt, StageV1.ByteCount() - restAt));
    REQUIRE(!changedMain.HasFailed());
    PackageProgram same(bench.types, "ls-class-key-same", StageV1, StageManifest, OtherV1,
                        StagePackage);
    PackageProgram otherChanged(bench.types, "ls-class-key-other", StageV1, StageManifest, OtherV2,
                                StagePackage);
    PackageProgram mainChanged(bench.types, "ls-class-key-main", changedMain.View(), StageManifest,
                               OtherV1, StagePackage);
    REQUIRE(same.written && otherChanged.written && mainChanged.written);

    auto bare = bench.scene.DerivedKey(bench.cook.processor, SparksLevelId);
    REQUIRE(bare);
    ContentHash first{};
    REQUIRE(bench.KeyWith(bench.program.ListPath(), first));
    ContentHash again{};
    REQUIRE(bench.KeyWith(same.ListPath(), again));
    ContentHash other{};
    REQUIRE(bench.KeyWith(otherChanged.ListPath(), other));
    ContentHash main{};
    REQUIRE(bench.KeyWith(mainChanged.ListPath(), main));
    CHECK(again == first);
    CHECK(other == first);
    CHECK(!(main == first));
    CHECK(!(bare.Value() == first));
    CHECK(logs.Warnings() == 0);
}

// Breaker가 한 Tick에 두 위치에서 레벨 스크립트 파괴를 요청한다: 요청은 무시되고(Stage1은 Level의
// 레벨 스크립트 그대로) 위치마다 Warning 하나(Sparks 함수·모듈·줄:열·엔진 함수 이름)뿐이며 World의
// instance당 Warning은 없다. VM은 위치마다 한 항목에 횟수를 센다. 그 뒤 C++ 요청은 지금처럼 World
// Warning 하나다.
TEST(ScriptLevelScript_RequestDestroyReportedPerSite) {
    Logs logs;
    StageBench bench("ls-per-site");
    REQUIRE(bench.ready);
    REQUIRE(bench.Author(GateCount, true));
    LoadedStage loaded(bench);
    REQUIRE(loaded.ready);
    World& world = *loaded.load.world;
    const ObjectHandle stage = world.GetLevelScript(loaded.record.level.Level());
    REQUIRE(!stage.IsNull());
    REQUIRE(loaded.Tick(BreakerFrames));
    CHECK(world.GetLevelScript(loaded.record.level.Level()) == stage);
    CHECK(CountLogs(logs, IgnoredText) == 2);
    CHECK(logs.Warnings() == 2);

    ScriptRuntime* const runtime = loaded.game.host.Session().Runtime();
    REQUIRE(runtime != nullptr);
    const Span<const sparks::VmIgnoredSite> sites = runtime->Session().IgnoredSites();
    REQUIRE(sites.Size() == 2);
    CHECK(CountLogs(logs, IgnoredSiteHead) == 2);
    for (const sparks::VmIgnoredSite& site : sites) {
        CHECK(site.count == BreakerFrames);
        CHECK(site.reason == LevelScriptDestroyReason);
        CHECK(site.instance != 0);
        CHECK(site.location.line != 0);
        // Warning 문장이 이 위치(줄:열)를 적는다.
        StringBuilder<128> fragment(bench.Alloc());
        REQUIRE(fragment
                    .TryAppendFormat("{}{}:{}: Actor.{}", IgnoredSiteHead, site.location.line,
                                     site.location.column, IgnoredText)
                    .IsOk());
        CHECK(CountLogs(logs, fragment.View()) == 1);
    }

    CHECK(sites[0].location.line != sites[1].location.line); // 두 줄의 두 위치
    CHECK(runtime->Session().Faults().IsEmpty());

    REQUIRE(world.With<Actor>(stage, [](Actor& actor) noexcept { actor.RequestDestroy(); }));
    CHECK(logs.Warnings() == 3);
    CHECK(CountLogs(logs, IgnoredText) == 2);
}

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
