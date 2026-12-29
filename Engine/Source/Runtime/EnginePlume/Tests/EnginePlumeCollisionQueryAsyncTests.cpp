#include <Collision/CollisionTypes.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Plume/PlumeLimits.h>
#include <TestSupport/Test.h>

#include "EnginePlumeCollisionQueryHarness.h"
#include "EnginePlumeCollisionQueryWorld.h"

// PU8g5 CollisionQueryPort 비동기 함수 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.5·9.22.6·9.22.8절). 실행 객체를 물리 World 효과
// 인스턴스에 붙여 묶음 차례(앞 tick → VM → 뒤 tick → 프레임 끝)대로 직접 부른다: 번호 차례, 한
// step 늦은 결과, 돌리는 때(프레임 끝·다음 앞 tick)와 그때의 물리 상태, CVar, 결과 수명, LWC,
// 인스턴스 데이터 다시 만들기. World 흐름(묶음·solo·step·재설정)은 PlumeCook 시험(PUD411)이 본다.
namespace engine_plume_collision_query_async_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_collision_test;

namespace {

constexpr double PositionTolerance = 1.0e-2;
constexpr float TraceTop = 100.0f;
constexpr float TraceBottom = -300.0f;
constexpr float SecondX = 100.0f;
constexpr double MovedFloorZ = -150.0;
constexpr float MovedTopZ = -100.0f;
// LWC 시험의 소유자 자리(tile 크기 배수)와 tile 원점에서 바닥·질의까지의 거리(cm)다.
constexpr double FarTiles = 2.25;
constexpr float LocalX = 1000.0f;
constexpr float LocalY = 2000.0f;

bool Near(float value, double expected) noexcept {
    return math::Abs(static_cast<double>(value) - expected) <= PositionTolerance;
}

bool NearVec(const Vec3& value, const Vec3& expected) noexcept {
    return Near(value.x, expected.x) && Near(value.y, expected.y) && Near(value.z, expected.z);
}

TraceRow Down(float x, float y = 0.0f, int32 previous = 0) noexcept {
    TraceRow row;
    row.start = Vec3(x, y, TraceTop);
    row.end = Vec3(x, y, TraceBottom);
    row.previous = previous;
    return row;
}

ObjectHandle SpawnFloor(CollisionWorldRig& rig, const Vec3d& center) noexcept {
    CollisionBoxSpec floor;
    floor.center = center;
    floor.material = FloorMaterial();
    return rig.SpawnBox(floor);
}

} // namespace

// 번호와 한 step 늦은 결과: 첫 step 번호는 행 차례 1…n(건너뛴 행·길이 0·입력 검사는 0)이고 같은
// step의 둘째 호출이 이어 받는다. 결과는 무효다. 뒤 tick이 넘기고 프레임 끝이 돌린 뒤 다음 step은
// 지난 번호로 hit를 읽는다(범위 밖·0·음수 번호는 0). 프레임 끝이 없으면 다음 앞 tick이 돌린다.
// CVar 0이면 쌓지 않지만 지난 결과는 읽고, 쌓은 뒤 끈 질의는 돈다. 질의 없는 step 뒤 결과는
// 비고, 돌리기는 그때의 물리 상태(옮긴 바닥)다.
TEST(EnginePlumeCollisionQueryPort_AsyncFrames) {
    CollisionVariables variables;
    CollisionWorldRig rig;
    REQUIRE(rig.started);
    const ObjectHandle floor = SpawnFloor(rig, Vec3d(0.0, 0.0, -50.0));
    REQUIRE(!floor.IsNull());
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);

    // step 1: 쌓기.
    CHECK(!harness.Tick());
    TraceRow skipped = Down(0.0f);
    skipped.skip = true;
    TraceRow empty;
    empty.start = Vec3(0.0f, 0.0f, TraceTop);
    empty.end = empty.start;
    TraceRow badChannel = Down(0.0f);
    badChannel.channel = static_cast<int32>(CollisionChannelCount);
    const TraceRow first[] = {Down(0.0f), skipped, empty, badChannel, Down(SecondX)};
    const PortVmResult queued = harness.Run(true, first);
    REQUIRE(queued.ran);
    const int32 expectedNext[] = {1, 0, 0, 0, 2};
    for (int32 row = 0; row < 5; ++row) {
        const TraceOut out = ReadOut(queued, row, true);
        CHECK(out.next == expectedNext[row]);
        CHECK(out.IsEmpty());
    }

    const TraceOut third = harness.Async(Down(0.0f, SecondX));
    CHECK(third.next == 3 && third.IsEmpty());
    CHECK(!harness.PostTick());
    CHECK(harness.State().hasPending);
    CHECK(harness.State().pending.Size() == 3);
    CHECK(harness.State().queued.IsEmpty());
    harness.FrameEnd();
    CHECK(!harness.State().hasPending);
    CHECK(harness.State().pending.IsEmpty());
    REQUIRE(harness.State().results.Size() == 3);

    // step 2: 지난 번호로 읽기(같은 행이 다시 쌓는다).
    CHECK(!harness.Tick());
    const TraceRow second[] = {Down(0.0f, 0.0f, 1), Down(0.0f, 0.0f, 2), Down(0.0f, 0.0f, 3),
                               Down(0.0f, 0.0f, 0), Down(0.0f, 0.0f, 4), Down(0.0f, 0.0f, -1)};
    const PortVmResult read = harness.Run(true, second);
    REQUIRE(read.ran);
    const TraceOut one = ReadOut(read, 0, true);
    const TraceOut two = ReadOut(read, 1, true);
    const TraceOut three = ReadOut(read, 2, true);
    CHECK(one.valid && NearVec(one.position, Vec3::Zero()));
    CHECK(NearVec(one.normal, Vec3(0.0f, 0.0f, 1.0f)));
    CHECK(one.friction == static_cast<float>(FloorFriction));
    CHECK(one.restitution == static_cast<float>(FloorRestitution));
    CHECK(one.surface == FloorSurface);
    CHECK(two.valid && NearVec(two.position, Vec3(SecondX, 0.0f, 0.0f)));
    CHECK(three.valid && NearVec(three.position, Vec3(0.0f, SecondX, 0.0f)));
    for (int32 row = 3; row < 6; ++row) {
        CHECK(ReadOut(read, row, true).IsEmpty());
    }

    for (int32 row = 0; row < 6; ++row) {
        CHECK(ReadOut(read, row, true).next == row + 1);
    }

    // 쌓은 뒤 CVar를 끈다: 그 질의는 돌고, 꺼진 동안 지난 결과는 읽히며 새로 쌓지 않는다.
    REQUIRE(variables.SetEnabled(false));
    CHECK(!harness.PostTick());
    harness.FrameEnd();
    REQUIRE(harness.State().results.Size() == 6);
    CHECK(!harness.Tick());
    const TraceOut disabled = harness.Async(Down(0.0f, 0.0f, 2));
    CHECK(disabled.next == 0);
    CHECK(disabled.valid && NearVec(disabled.position, Vec3::Zero()));
    CHECK(harness.State().queued.IsEmpty());
    REQUIRE(variables.SetEnabled(true));

    // 질의 없는 step(위 step은 쌓지 않았다) 뒤 결과는 빈다.
    CHECK(!harness.PostTick());
    harness.FrameEnd();
    CHECK(harness.State().results.IsEmpty());
    CHECK(!harness.Tick());
    CHECK(harness.Async(Down(0.0f, 0.0f, 1)).IsEmpty());

    // 프레임 끝 없이 다음 앞 tick이 돌린다.
    CHECK(!harness.PostTick());
    CHECK(harness.State().hasPending);
    CHECK(!harness.Tick());
    CHECK(!harness.State().hasPending);
    REQUIRE(harness.State().results.Size() == 1);
    CHECK(harness.Async(Down(0.0f, 0.0f, 1)).valid);

    // 쌓은 뒤 바닥을 옮기면 돌린 때(World tick 뒤 프레임 끝)의 바닥을 맞힌다.
    CHECK(!harness.PostTick());
    REQUIRE(rig.MoveBox(floor, Vec3d(0.0, 0.0, MovedFloorZ)));
    REQUIRE(rig.Tick());
    harness.FrameEnd();
    CHECK(!harness.Tick());
    const TraceOut moved = harness.Async(Down(0.0f, 0.0f, 1));
    CHECK(moved.valid && NearVec(moved.position, Vec3(0.0f, 0.0f, MovedTopZ)));

    // 결과는 다음 돌리기까지 남는다(tick 없이 여러 번 읽어도 같다).
    CHECK(harness.Async(Down(0.0f, 0.0f, 1)).valid);
    CHECK(harness.State().queued.Size() == 2);
}

// LWC: 소유자가 tile 2개 밖이면 입력은 tile 상대 시뮬레이션 좌표이고(World = 입력 + tile 원점),
// 출력 위치도 tile 상대다(동기·비동기).
TEST(EnginePlumeCollisionQueryPort_Lwc) {
    CollisionWorldRig rig;
    REQUIRE(rig.started);
    const double tileSize = static_cast<double>(PlumeLwcTileSize);
    PlumeSystemInstance* instance =
        rig.AddEffectAt(Vec3d(FarTiles * tileSize, -FarTiles * tileSize, 0.0));
    REQUIRE(instance != nullptr);
    const Vec3 tile = instance->LwcTile();
    REQUIRE(math::Abs(tile.x) >= 2.0f && math::Abs(tile.y) >= 2.0f);
    const Vec3d origin = Vec3d(tile) * tileSize;
    REQUIRE(!SpawnFloor(rig, origin + Vec3d(LocalX, LocalY, -50.0)).IsNull());
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);

    const TraceOut sync = harness.Sync(Down(LocalX, LocalY));
    CHECK(sync.valid && NearVec(sync.position, Vec3(LocalX, LocalY, 0.0f)));
    CHECK(sync.friction == static_cast<float>(FloorFriction));
    // tile 원점의 바닥 밖(World 원점 근처 질의 — 맞을 것이 없다).
    CHECK(harness.Sync(Down(0.0f)).IsEmpty());

    CHECK(!harness.Tick());
    CHECK(harness.Async(Down(LocalX, LocalY)).next == 1);
    REQUIRE(harness.State().queued.Size() == 1);
    CHECK(harness.State().queued[0].start == origin + Vec3d(LocalX, LocalY, TraceTop));
    CHECK(!harness.PostTick());
    harness.FrameEnd();
    REQUIRE(harness.State().results.Size() == 1);
    CHECK(harness.State().results[0].position.x > tileSize);
    CHECK(!harness.Tick());
    const TraceOut async = harness.Async(Down(LocalX, LocalY, 1));
    CHECK(async.valid && NearVec(async.position, Vec3(LocalX, LocalY, 0.0f)));
}

// 인스턴스 데이터를 다시 만들면(해제 → 초기화 — 묶음 재설정·재초기화 길) 쌓은 질의는 돌지 않고
// 버려지며 지난 번호는 무효다.
TEST(EnginePlumeCollisionQueryPort_Reset) {
    world_physics_test::NullPhysicsScene scene;
    scene.scriptedHit = true;
    scene.hitToReturn.blockingHit = true;
    CollisionWorldRig rig(&scene);
    REQUIRE(rig.started);
    PlumeSystemInstance* instance = rig.AddEffectAt(Vec3d::Zero());
    REQUIRE(instance != nullptr);
    SystemAllocator allocator;
    const CollisionQueryPortRuntime runtime(allocator);
    CollisionQueryHarness harness(runtime, instance);
    REQUIRE(harness.initialized);

    CHECK(harness.Async(Down(0.0f)).next == 1);
    CHECK(!harness.PostTick());
    harness.FrameEnd();
    REQUIRE(scene.traceCalls == 1);
    CHECK(harness.Async(Down(0.0f, 0.0f, 1)).valid);
    CHECK(!harness.PostTick());
    CHECK(harness.Async(Down(0.0f)).next == 1);

    harness.Destroy();
    harness.Init();
    REQUIRE(harness.initialized);
    CHECK(scene.traceCalls == 1);
    CHECK(!harness.State().hasPending);
    CHECK(harness.State().queued.IsEmpty() && harness.State().pending.IsEmpty() &&
          harness.State().results.IsEmpty());
    CHECK(!harness.Tick());
    CHECK(harness.Async(Down(0.0f, 0.0f, 1)).IsEmpty());
    CHECK(scene.traceCalls == 1);
}

} // namespace engine_plume_collision_query_async_tests_file
