#include "ScriptLevelTryoutScene.h"

#include <LevelAssets/LevelAdopt.h>
#include <LevelAssetsEditor/TryoutLevelCells.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <ScriptGame/ScriptRegistryBinder.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 다른 스트리밍 셀의 Actor를 가리키는 Sparks 참조의 끝단 시험이다(Docs/Design/ScriptRuntime/
// 52-EI4e.ko.md 52.2절): 저작 레벨을 Tryout 본문으로 떠 주 본문과 셀 둘로 나누고, 셀을 올리고
// 내리며
// `@edit var Target: Door?`가 대상이 있을 때만 이어지는지 본다. 셀 나누기는 쿠킹과 같은 코드다.
using namespace rocks;
using namespace rocks::test::script_level_package;
using namespace rocks::test::script_level_tryout;
using rocks::test::script_world::Logs;
using world_fixture::SaveComponent;

namespace script_level_link_tests_file {

namespace {

// Heard는 이어진 문의 Level이 바뀐 횟수다(이을 때의 전달 포함).
constexpr StringView DoorProgram = R"(class Door : Actor {
    @save var Level: int = 1;
}

struct Slot {
    @edit var Gate: Door?;
    @edit var Weight: int = 0;
}

open class Switch : Actor {
    @edit var Target: Door?;
    @edit var Spares: Array<Door> = [];
    @edit var Seat: Slot = Slot(Weight: 3);
    var Heard: int = 0;

    on Target.Level.Changed() { Heard = Heard + 1; }
}

class Rack : Switch {
    on Awake() {
        if (let near = Target) { Spares.Insert(0, near); }
    }
}
)";

// 값 필드 Extra와 component Sign을 더한 판이다. 필드만 더하면 객체가 제자리에서 바뀌고, 선언
// component가 바뀌어야 다시 만든다.
constexpr StringView DoorProgramGrown = R"(class Door : Actor {
    @save var Level: int = 1;
}

struct Slot {
    @edit var Gate: Door?;
    @edit var Weight: int = 0;
}

open class Switch : Actor {
    @edit var Target: Door?;
    @edit var Spares: Array<Door> = [];
    @edit var Seat: Slot = Slot(Weight: 3);
    var Heard: int = 0;
    var Extra: string = "new";
    let Sign = SceneComponent();

    on Target.Level.Changed() { Heard = Heard + 1; }
}

class Rack : Switch {
    on Awake() {
        if (let near = Target) { Spares.Insert(0, near); }
    }
}
)";

constexpr StringView DoorManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Door", "id": "00000000000000000000000000001d41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Door.Level", "id": "00000000000000000000000000001d51", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Slot", "id": "00000000000000000000000000001d42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Gate", "id": "00000000000000000000000000001d52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Weight", "id": "00000000000000000000000000001d53", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Switch", "id": "00000000000000000000000000001d43", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Target", "id": "00000000000000000000000000001d54", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Spares", "id": "00000000000000000000000000001d55", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Seat", "id": "00000000000000000000000000001d56", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Heard", "id": "00000000000000000000000000001d57", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Rack", "id": "00000000000000000000000000001d44", "aliases": [], "retired": false }
] })json";

// 필드를 더한 판의 ID manifest다.
constexpr StringView DoorManifestGrown = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Door", "id": "00000000000000000000000000001d41", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Door.Level", "id": "00000000000000000000000000001d51", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Slot", "id": "00000000000000000000000000001d42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Gate", "id": "00000000000000000000000000001d52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Slot.Weight", "id": "00000000000000000000000000001d53", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Switch", "id": "00000000000000000000000000001d43", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Target", "id": "00000000000000000000000000001d54", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Spares", "id": "00000000000000000000000000001d55", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Seat", "id": "00000000000000000000000000001d56", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Heard", "id": "00000000000000000000000000001d57", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Switch.Extra", "id": "00000000000000000000000000001d58", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Switch.Sign", "id": "00000000000000000000000000001d59", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Rack", "id": "00000000000000000000000000001d44", "aliases": [], "retired": false }
] })json";

constexpr TypeId DoorType{0, 0x1d41};
constexpr TypeId SwitchType{0, 0x1d43};
constexpr TypeId RackType{0, 0x1d44};
constexpr Guid DoorLevelId{0, 0x1d51};
constexpr Guid SlotGateId{0, 0x1d52};
constexpr Guid TargetId{0, 0x1d54};
constexpr Guid SparesId{0, 0x1d55};
constexpr Guid SeatId{0, 0x1d56};
constexpr Guid HeardId{0, 0x1d57};
constexpr Guid SwitchExtraId{0, 0x1d58};

constexpr double CellSize = 1000.0;
constexpr int GameFrames = 3;

// 자리들이다: `Target`, `Spares[1]`, `Seat.Gate`.
constexpr PathStep TargetPath[] = {{TargetId}};
constexpr PathStep SparePath[] = {{SparesId, 1, PathSelector::Index}};
constexpr PathStep GatePath[] = {{SeatId}, {SlotGateId}};
constexpr PathStep SparesPath[] = {{SparesId}};

ObjectHandle ReadRef(World& world, ObjectHandle object, Span<const PathStep> path) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    auto read = PathRead(world.Objects(), world.Access(), object, PropertyPath{path}, value);
    // 최상위 필드는 사라진 대상의 옛 handle을 그대로 준다. 스크립트처럼 null로 본다.
    return read && world.Objects().AcquireType(world.Access(), value.reference) ? value.reference
                                                                                : ObjectHandle{};
}

bool WriteRef(World& world, ObjectHandle object, Span<const PathStep> path,
              ObjectHandle target) noexcept {
    FieldValue value(world.Objects().ObjectAllocator());
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    return PathWrite(world.Objects(), world.Access(), object, PropertyPath{path}, value).IsOk() ||
           FailWith("write", "reference");
}

// 빈 원소를 at 자리에 끼운다.
bool InsertSpare(World& world, ObjectHandle object, uint32 at) noexcept {
    const PathStep step{SparesId, at, PathSelector::Index};
    // 단일 값 원소는 값과 함께 끼운다. 빈 weak 참조다.
    FieldValue empty(world.Objects().ObjectAllocator());
    empty.kind = ValueKind::WeakObjectReference;
    return PathInsertElement(world.Objects(), world.Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, &empty)
               .IsOk() ||
           FailWith("insert", "spare");
}

// 저작 레벨: 가까운 셀에 스위치 둘(near — 먼 문, local — 가까운 문)과 가까운 문, 먼 셀에 먼 문, 주
// 본문에 스위치 하나(always — 먼 문)다.
struct LinkBench {
    // rack이 참이면 `on Awake`에서 배열을 고치는 Rack을 가까운 셀에 더한다.
    explicit LinkBench(const char* tag, bool rack = false) noexcept
        : withRack(rack), program(types, tag, DoorProgram, DoorManifest, OtherV1),
          scene(types, tag), author(scene, program.ListPath()), body(types.env.allocator),
          host(tryoutTypes.allocator, program.ListPath()), cells(tryoutTypes.allocator) {
        ready = types.prepared && program.written && scene.Start() && author.Open() && Author() &&
                Encode() && tryoutTypes.registered && host.ready;
    }

    ObjectHandle Spawn(TypeId type, double x, bool placed) noexcept {
        World& world = *author.world;
        SpawnParams params;
        params.level = author.levelHandle;
        auto actor = world.SpawnActor(type, params);
        if (!actor) {
            return {};
        }

        if (!placed) {
            // 위치와 상관없이 늘 로드한다.
            const bool always = world
                                    .With<Actor>(actor.Value(),
                                                 [](Actor& value) noexcept {
                                                     return value.SetSpatiallyLoaded(false);
                                                 })
                                    .IsOk();
            return always ? actor.Value() : ObjectHandle{};
        }

        auto root = world.AddComponent<SaveComponent>(actor.Value());
        const bool moved =
            root &&
            world
                .With<Actor>(
                    actor.Value(),
                    [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); })
                .IsOk() &&
            world
                .With<SceneComponent>(root.Value(),
                                      [&](SceneComponent& value) noexcept {
                                          return value.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
                                      })
                .IsOk();
        return moved ? actor.Value() : ObjectHandle{};
    }

    bool Author() noexcept {
        World& world = *author.world;
        const bool enabled = world
                                 .With<WorldSettings>(world.LevelWorldSettings(author.levelHandle),
                                                      [](WorldSettings& settings) noexcept {
                                                          settings.streaming.enabled = true;
                                                          settings.streaming.mainGrid.cellSize =
                                                              CellSize;
                                                      })
                                 .IsOk();
        const ObjectHandle farDoor = Spawn(DoorType, 5100.0, true);
        const ObjectHandle nearDoor = Spawn(DoorType, 100.0, true);
        const ObjectHandle near = Spawn(SwitchType, 100.0, true);
        const ObjectHandle local = Spawn(SwitchType, 100.0, true);
        const ObjectHandle always = Spawn(SwitchType, 0.0, false);
        if (!enabled || farDoor.IsNull() || nearDoor.IsNull() || near.IsNull() || local.IsNull() ||
            always.IsNull()) {
            return FailWith("author", "spawn");
        }

        if (withRack) {
            const ObjectHandle rack = Spawn(RackType, 100.0, true);
            if (rack.IsNull() || !WriteRef(world, rack, TargetPath, nearDoor) ||
                !InsertSpare(world, rack, 0) || !InsertSpare(world, rack, 1)) {
                return FailWith("author", "rack");
            }

            const PathStep first{SparesId, 0, PathSelector::Index};
            if (!WriteRef(world, rack, Span<const PathStep>(&first, 1), farDoor) ||
                !WriteRef(world, rack, SparePath, farDoor)) {
                return FailWith("author", "rack references");
            }

            rackId = world.GetEntityId(rack);
        }

        farDoorId = world.GetEntityId(farDoor);
        nearDoorId = world.GetEntityId(nearDoor);
        nearId = world.GetEntityId(near);
        localId = world.GetEntityId(local);
        alwaysId = world.GetEntityId(always);
        return WriteRef(world, near, TargetPath, farDoor) && InsertSpare(world, near, 0) &&
               InsertSpare(world, near, 1) && WriteRef(world, near, SparePath, farDoor) &&
               WriteRef(world, near, GatePath, farDoor) &&
               WriteRef(world, local, TargetPath, nearDoor) &&
               WriteRef(world, always, TargetPath, farDoor);
    }

    bool Encode() noexcept {
        Allocator& allocator = types.env.allocator;
        World& world = *author.world;
        ScriptRegistryBinder binder(allocator, types.env.types, ScriptRegistryContext{});
        auto encoded = binder.Install();
        if (encoded) {
            encoded = binder.SetHost(&author.opened.host);
        }

        if (encoded) {
            encoded = SyncLevelsForTryout(world);
        }

        if (encoded) {
            encoded = EncodeLevelForTryout(allocator, world, author.levelHandle, body);
        }

        if (encoded) {
            encoded = EncodeLevelStreamingForTryout(allocator, world, author.levelHandle,
                                                    scene.hooks, *scene.set, body);
        }

        return encoded.IsOk() || FailWith("encode", ErrorCodeName(encoded.Error()));
    }

    // 주 본문을 나눠 world에 편입한다.
    bool OpenMap(World& world) noexcept {
        ScriptRegistryBinder binder(tryoutTypes.allocator, tryoutTypes.types);
        if (!binder.Install() || !binder.SetHost(&host.host)) {
            return FailWith("map", "binder");
        }

        TryoutLevelAdoption report;
        auto prepared =
            PrepareTryoutStreamingLevel(tryoutTypes.allocator, world, body, cells, report, nullptr);
        if (!prepared || !AdoptPreparedTryoutLevel(world, Move(prepared.Value()), report)) {
            return FailWith("map", prepared ? "adopt" : ErrorCodeName(prepared.Error()));
        }

        return true;
    }

    // 칸 x의 셀을 편입한 Level이다(실패하면 null).
    ObjectHandle OpenCell(World& world, int64 x) noexcept {
        for (uint32 cell = 0; cell < cells.records.Size(); ++cell) {
            if (cells.records[cell].x != x) {
                continue;
            }

            auto prepared =
                PrepareTryoutCell(tryoutTypes.allocator, world, body, cells, cell, nullptr);
            if (!prepared) {
                static_cast<void>(FailWith("cell", ErrorCodeName(prepared.Error())));
                return {};
            }

            auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
            return adopted ? adopted.Value().level : ObjectHandle{};
        }

        static_cast<void>(FailWith("cell", "missing"));
        return {};
    }

    // 아래 멤버를 만드는 생성자가 쓰므로 먼저 둔다.
    bool withRack = false;
    PackageTypes types;
    PackageProgram program;
    PackageScene scene;
    SparksAuthor author;
    TryoutLevelBody body;
    TryoutTypes tryoutTypes;
    OpenedHost host;
    TryoutLevelCells cells;
    Guid farDoorId;
    Guid nearDoorId;
    Guid nearId;
    Guid localId;
    Guid alwaysId;
    Guid rackId;
    bool ready = false;
};

bool Advance(World& world) noexcept {
    for (int frame = 0; frame < GameFrames; ++frame) {
        if (!world.Tick(SceneTimeStep.fixedStepSeconds)) {
            return FailWith("tick", "world");
        }
    }

    return true;
}

bool CloseCell(World& world, ObjectHandle level) noexcept {
    return (world.DestroyLevel(level) && world.Settle()) || FailWith("cell", "close");
}

constexpr int64 NearCell = 0;
constexpr int64 FarCell = 5;

} // namespace

// 느슨한 참조는 셀을 묶지 않고, 어느 셀이 먼저 와도 이어지며, 내려갔다 올라온 대상에도 다시
// 이어진다.
TEST(ScriptLevelLinks_FollowCells) {
    Logs logs;
    LinkBench bench("links-follow");
    REQUIRE(bench.ready);
    BoundWorld tryout(bench.tryoutTypes.allocator, bench.tryoutTypes.types, bench.host.host,
                      WorldKind::Tryout, 2);
    REQUIRE(tryout.ready);
    World& world = *tryout.world;
    REQUIRE(bench.OpenMap(world));
    REQUIRE(world.BeginPlay());
    REQUIRE(bench.cells.records.Size() == 2); // 가까운 셀과 먼 셀 — 문과 스위치가 묶이지 않았다
    const ObjectHandle always = world.FindActorByEntityId(bench.alwaysId);
    REQUIRE(!always.IsNull());
    CHECK(ReadRef(world, always, TargetPath).IsNull());
    CHECK(world.EntityLinkCount() == 1);

    // 가리키는 쪽이 먼저: 같은 셀의 문은 바로, 다른 셀의 문은 아직 없다.
    ObjectHandle nearLevel = bench.OpenCell(world, NearCell);
    REQUIRE(!nearLevel.IsNull());
    ObjectHandle near = world.FindActorByEntityId(bench.nearId);
    const ObjectHandle local = world.FindActorByEntityId(bench.localId);
    REQUIRE(!near.IsNull() && !local.IsNull());
    CHECK(world.EntityLinkCount() == 4); // always 하나, near 셋(같은 셀 참조는 행이 없다)
    CHECK(ReadRef(world, local, TargetPath) == world.FindActorByEntityId(bench.nearDoorId));
    CHECK(ReadRef(world, near, TargetPath).IsNull());
    REQUIRE(Advance(world));
    const int64 before = ReadInt(world, near, HeardId);

    // 대상이 오면 최상위·배열·struct 자리가 모두 이어지고 `on Target.…`이 연결된다.
    ObjectHandle farLevel = bench.OpenCell(world, FarCell);
    REQUIRE(!farLevel.IsNull());
    ObjectHandle door = world.FindActorByEntityId(bench.farDoorId);
    REQUIRE(!door.IsNull());
    CHECK(ReadRef(world, always, TargetPath) == door);
    CHECK(ReadRef(world, near, TargetPath) == door);
    CHECK(ReadRef(world, near, SparePath) == door);
    CHECK(ReadRef(world, near, GatePath) == door);
    REQUIRE(Advance(world));
    const int64 linked = ReadInt(world, near, HeardId);
    CHECK(linked > before);
    REQUIRE(WriteInt(world, door, DoorLevelId, 5));
    REQUIRE(Advance(world));
    CHECK(ReadInt(world, near, HeardId) == linked + 1);

    // 대상이 내려가면 null이고, 다시 오면 새 문에 다시 이어진다.
    REQUIRE(CloseCell(world, farLevel));
    CHECK(ReadRef(world, near, TargetPath).IsNull());
    CHECK(world.EntityLinkCount() == 4);
    REQUIRE(Advance(world));
    farLevel = bench.OpenCell(world, FarCell);
    REQUIRE(!farLevel.IsNull());
    door = world.FindActorByEntityId(bench.farDoorId);
    CHECK(!door.IsNull() && ReadRef(world, near, TargetPath) == door);
    CHECK(ReadRef(world, near, GatePath) == door);

    // 가리키는 쪽이 내려가면 그 연결만 없어지고, 대상이 있는 채로 다시 오면 바로 이어진다.
    REQUIRE(CloseCell(world, nearLevel));
    CHECK(world.EntityLinkCount() == 1);
    nearLevel = bench.OpenCell(world, NearCell);
    REQUIRE(!nearLevel.IsNull());
    near = world.FindActorByEntityId(bench.nearId);
    REQUIRE(!near.IsNull());
    CHECK(ReadRef(world, near, TargetPath) == door);
    CHECK(ReadRef(world, near, SparePath) == door);
    CHECK(world.EntityLinkCount() == 4);
    CHECK(logs.Warnings() == 0);
}

// 게임이 바꾼 자리는 다시 채우지 않는다: 다른 문, 대상이 있을 때의 null, 원소 수를 바꾼 배열.
TEST(ScriptLevelLinks_KeepGameWrites) {
    Logs logs;
    LinkBench bench("links-writes");
    REQUIRE(bench.ready);
    BoundWorld tryout(bench.tryoutTypes.allocator, bench.tryoutTypes.types, bench.host.host,
                      WorldKind::Tryout, 2);
    REQUIRE(tryout.ready);
    World& world = *tryout.world;
    REQUIRE(bench.OpenMap(world));
    REQUIRE(world.BeginPlay());
    REQUIRE(!bench.OpenCell(world, NearCell).IsNull());
    const ObjectHandle near = world.FindActorByEntityId(bench.nearId);
    const ObjectHandle always = world.FindActorByEntityId(bench.alwaysId);
    const ObjectHandle nearDoor = world.FindActorByEntityId(bench.nearDoorId);
    REQUIRE(!near.IsNull() && !always.IsNull() && !nearDoor.IsNull());

    // 대상이 없는 동안 쓴 값은 남는다.
    REQUIRE(WriteRef(world, near, TargetPath, nearDoor));
    ObjectHandle farLevel = bench.OpenCell(world, FarCell);
    REQUIRE(!farLevel.IsNull());
    const ObjectHandle door = world.FindActorByEntityId(bench.farDoorId);
    CHECK(ReadRef(world, near, TargetPath) == nearDoor);
    CHECK(ReadRef(world, always, TargetPath) == door);
    CHECK(ReadRef(world, near, GatePath) == door);
    CHECK(world.EntityLinkCount() == 3);

    // 대상이 있을 때 지운 자리와, 앞에 원소를 끼운 배열이다.
    REQUIRE(WriteRef(world, always, TargetPath, ObjectHandle{}));
    REQUIRE(InsertSpare(world, near, 0));
    REQUIRE(CloseCell(world, farLevel));
    CHECK(world.EntityLinkCount() == 1); // Seat.Gate만 남는다
    farLevel = bench.OpenCell(world, FarCell);
    REQUIRE(!farLevel.IsNull());
    CHECK(ReadRef(world, always, TargetPath).IsNull());
    CHECK(ReadRef(world, near, TargetPath) == nearDoor);
    CHECK(ReadRef(world, near, SparePath).IsNull());
    CHECK(ReadRef(world, near, GatePath) == world.FindActorByEntityId(bench.farDoorId));
    auto count = PathCount(world.Objects(), world.Access(), near, PropertyPath{SparesPath});
    CHECK(count && count.Value() == 3);
    CHECK(logs.Warnings() == 0);
}

// 대상이 있을 때 지운 자리는 그 뒤 대상 Actor가 먼저 파괴되고 셀이 다시 와도 비어 있다. 대상을
// 그대로 가리키던 자리는 새 대상에 이어진다.
TEST(ScriptLevelLinks_ClearedBeforeTargetDies) {
    Logs logs;
    LinkBench bench("links-cleared");
    REQUIRE(bench.ready);
    BoundWorld tryout(bench.tryoutTypes.allocator, bench.tryoutTypes.types, bench.host.host,
                      WorldKind::Tryout, 2);
    REQUIRE(tryout.ready);
    World& world = *tryout.world;
    REQUIRE(bench.OpenMap(world));
    REQUIRE(world.BeginPlay());
    REQUIRE(!bench.OpenCell(world, NearCell).IsNull());
    ObjectHandle farLevel = bench.OpenCell(world, FarCell);
    REQUIRE(!farLevel.IsNull());
    const ObjectHandle near = world.FindActorByEntityId(bench.nearId);
    const ObjectHandle always = world.FindActorByEntityId(bench.alwaysId);
    REQUIRE(!near.IsNull() && !always.IsNull());
    REQUIRE(world.EntityLinkCount() == 4);

    REQUIRE(WriteRef(world, always, TargetPath, ObjectHandle{}));
    REQUIRE(WriteRef(world, near, SparePath, ObjectHandle{}));
    REQUIRE(world.DestroyActor(world.FindActorByEntityId(bench.farDoorId)));
    CHECK(world.EntityLinkCount() == 2); // near의 Target과 Seat.Gate
    REQUIRE(Advance(world));
    CHECK(ReadRef(world, near, TargetPath).IsNull());

    REQUIRE(CloseCell(world, farLevel));
    REQUIRE(!bench.OpenCell(world, FarCell).IsNull());
    const ObjectHandle door = world.FindActorByEntityId(bench.farDoorId);
    REQUIRE(!door.IsNull());
    CHECK(ReadRef(world, always, TargetPath).IsNull());
    CHECK(ReadRef(world, near, SparePath).IsNull());
    CHECK(ReadRef(world, near, TargetPath) == door);
    CHECK(ReadRef(world, near, GatePath) == door);
    CHECK(logs.Warnings() == 0);
}

// `on Awake`가 앞에 원소를 끼운 배열은 쿠킹한 index가 다른 원소라 채우지 않는다.
TEST(ScriptLevelLinks_ArrayChangedInAwake) {
    Logs logs;
    LinkBench bench("links-awake", true);
    REQUIRE(bench.ready);
    BoundWorld tryout(bench.tryoutTypes.allocator, bench.tryoutTypes.types, bench.host.host,
                      WorldKind::Tryout, 2);
    REQUIRE(tryout.ready);
    World& world = *tryout.world;
    REQUIRE(bench.OpenMap(world));
    REQUIRE(world.BeginPlay());
    REQUIRE(!bench.OpenCell(world, NearCell).IsNull());
    const ObjectHandle rack = world.FindActorByEntityId(bench.rackId);
    REQUIRE(!rack.IsNull());
    auto count = PathCount(world.Objects(), world.Access(), rack, PropertyPath{SparesPath});
    REQUIRE(count && count.Value() == 3);
    REQUIRE(!bench.OpenCell(world, FarCell).IsNull());
    const PathStep first{SparesId, 0, PathSelector::Index};
    const PathStep last{SparesId, 2, PathSelector::Index};
    CHECK(ReadRef(world, rack, Span<const PathStep>(&first, 1)) ==
          world.FindActorByEntityId(bench.nearDoorId));
    CHECK(ReadRef(world, rack, SparePath).IsNull());
    CHECK(ReadRef(world, rack, Span<const PathStep>(&last, 1)).IsNull());
    CHECK(logs.Warnings() == 0);
}

// 클래스를 다시 읽어 스위치를 새로 만들어도 연결이 새 객체로 옮겨 간다.
TEST(ScriptLevelLinks_SurviveReload) {
    Logs logs;
    LinkBench bench("links-reload");
    REQUIRE(bench.ready);
    {
        BoundWorld tryout(bench.tryoutTypes.allocator, bench.tryoutTypes.types, bench.host.host,
                          WorldKind::Tryout, 2);
        REQUIRE(tryout.ready);
        World& world = *tryout.world;
        REQUIRE(bench.OpenMap(world));
        REQUIRE(world.BeginPlay());
        REQUIRE(!bench.OpenCell(world, NearCell).IsNull());
        REQUIRE(Advance(world));
        const ObjectHandle old = world.FindActorByEntityId(bench.alwaysId);

        Compiled grown(bench.types.env.allocator);
        const sparks::BytecodeModule* main = grown.Build(
            bench.types.schema.View(), DoorProgramGrown, "Main.spark", DoorManifestGrown);
        REQUIRE(main != nullptr);
        Compiled other(bench.types.env.allocator);
        const sparks::BytecodeModule* side =
            other.Build(bench.types.schema.View(), OtherV1, "Other.spark", OtherManifest);
        REQUIRE(side != nullptr);
        const sparks::BytecodeModule* const modules[] = {main, side};
        REQUIRE(bench.program.folder.WriteProgram(modules, {}));
        REQUIRE(bench.host.host.ReloadProgram());
        REQUIRE(Advance(world));

        const ObjectHandle always = world.FindActorByEntityId(bench.alwaysId);
        REQUIRE(!always.IsNull());
        CHECK(always != old);
        FieldValue extra(bench.types.env.allocator);
        const PathStep extraStep{SwitchExtraId};
        CHECK(PathRead(world.Objects(), world.Access(), always,
                       PropertyPath{Span<const PathStep>(&extraStep, 1)}, extra));
        CHECK(world.EntityLinkCount() == 4);
        REQUIRE(!bench.OpenCell(world, FarCell).IsNull());
        const ObjectHandle door = world.FindActorByEntityId(bench.farDoorId);
        const ObjectHandle near = world.FindActorByEntityId(bench.nearId);
        REQUIRE(!door.IsNull() && !near.IsNull());
        CHECK(ReadRef(world, always, TargetPath) == door);
        CHECK(ReadRef(world, near, SparePath) == door);
        CHECK(ReadRef(world, near, GatePath) == door);
    }

    CHECK(logs.Warnings() == 0);
}

} // namespace script_level_link_tests_file
