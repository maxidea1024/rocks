#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookLoadRig.h"

#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/EffectTickBehavior.h>
#include <EnginePlume/Tests/EnginePlumeCollisionQueryBox.h>
#include <Plume/PlumeLimits.h>
#include <World/Subsystem.h>
#include <World/WorldTypes.h>

// PU8g5c CollisionQuery 끝에서 끝·흐름 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.8절, PUD411). 쿠킹한 시스템(User.Col CollisionQueryPort,
// 입자 갱신이 효과 원점 위 500에서 아래 −500으로 동기·비동기 질의 — SystemCookCollision*)을 물리
// World(PhysicsWorldSubsystem)의 효과 컴포넌트로 돌린다. 바닥은 시험 상자(반 크기 500·500·50,
// 재질 마찰 0.4·반발 0.6·표면 3)다. 비동기 질의가 언제 도는지는 바닥을 옮기는 때로 본다: 질의가
// 돈 때의 바닥이 결과에 남는다.
namespace rocks::plume_collision_query_cook_test {

using namespace rocks::plume_system_cook_load_test;
using engine_plume_collision_test::CollisionQueryBox;

namespace {

constexpr double FloorFriction = 0.4;
constexpr double FloorRestitution = 0.6;
constexpr uint8 FloorSurface = 3;
constexpr Vec3d FloorHalfExtent = Vec3d(500.0, 500.0, 50.0);
// 바닥 중심 높이와 그 윗면 높이다(질의는 윗면에 맞는다).
constexpr double FloorCenterZ = 0.0;
constexpr float FloorTopZ = 50.0f;
constexpr double LoweredCenterZ = -100.0;
constexpr float LoweredTopZ = -50.0f;
constexpr double RaisedCenterZ = 100.0;
constexpr float RaisedTopZ = 150.0f;
// 효과가 자리 잡고 입자가 갱신을 몇 번 돈 뒤까지의 World tick 수다.
constexpr uint32 WarmFrames = 4;
constexpr int32 AdvanceSteps = 3;
constexpr uint32 PausedFrames = 2;

// 그 프레임 PreRender priority 1(효과의 모든 step 뒤·프레임 끝 hook 앞 — 15.4절)에 바닥을 옮기거나
// 파괴하는 시험 Subsystem이다. 할 일은 한 번 하고 지운다.
enum class FloorAction : uint8 {
    None,
    Move,
    Destroy
};

class FloorMover final : public WorldSubsystem {
public:
    void OnTickFunction(World& world, uint8, const TickContext&) noexcept override {
        const FloorAction now = action;
        action = FloorAction::None;
        if (now == FloorAction::Move) {
            CHECK(world
                      .With<CollisionQueryBox>(floor,
                                               [&](CollisionQueryBox& box) noexcept {
                                                   return box.SetRelativeLocation(target);
                                               })
                      .IsOk());
        } else if (now == FloorAction::Destroy) {
            ObjectHandle owner;
            (void)world.With<CollisionQueryBox>(floor, [&](CollisionQueryBox& box) noexcept {
                owner = box.GetOwner();
                return Result<void>::Success();
            });
            CHECK(world.DestroyActor(owner).IsOk());
        }
    }

    ObjectHandle floor;
    FloorAction action = FloorAction::None;
    Vec3d target;
};

BodyMaterial FloorMaterial() noexcept {
    BodyMaterial material;
    material.friction = FloorFriction;
    material.restitution = FloorRestitution;
    material.surfaceType = FloorSurface;
    return material;
}

// 입자 한 행의 질의 속성이다(bool은 VM 참 −1).
struct QueryRow {
    bool syncValid = false;
    Vec3 syncPosition;
    int32 queryId = 0;
    bool asyncValid = false;
    Vec3 asyncPosition;
    float asyncFriction = 0.0f;
    int32 secondQueryId = 0;
    int32 spawnQueryId = 0;
};

// 시험 World다: 쿠킹한 CollisionQuery 시스템 셋, PhysicsWorldSubsystem, FloorMover(PreRender
// priority 1 Tick 함수), 원점의 바닥.
struct CollisionCookWorld {
    CollisionCookWorld() noexcept {
        rig.collision = true;
        rig.physics = true;
        rig.extraSubsystem = MakeSubsystemType<WorldSubsystem, FloorMover>("PlumeFloorMover");
        Need(rig.StartAssets() && rig.StartWorld(), "collision cook rig did not start");
        mover = rig.world->GetSubsystem<FloorMover>();
        Need(mover != nullptr, "floor mover was not made");
        TickFunctionSettings late;
        late.phase = TickPhase::PreRender;
        late.priority = 1;
        Need(rig.world->RegisterSubsystemTickFunction(*mover, 0, late).IsOk(),
             "floor mover tick was not registered");
        floor = SpawnFloor(Vec3d(0.0, 0.0, FloorCenterZ));
        mover->floor = floor;
    }

    ObjectHandle SpawnFloor(const Vec3d& center) noexcept {
        auto actor = rig.world->SpawnActorDeferred<CookLoadActor>();
        Need(static_cast<bool>(actor), "floor actor was not spawned");
        auto component = rig.world->AddComponent<CollisionQueryBox>(actor.Value());
        Need(static_cast<bool>(component), "floor box was not added");
        Need(rig.world
                     ->With<CollisionQueryBox>(
                         component.Value(),
                         [&](CollisionQueryBox& box) noexcept {
                             box.SetFallbackMaterial(FloorMaterial());
                             if (auto sized = box.SetBoxExtent(FloorHalfExtent); !sized) {
                                 return sized;
                             }

                             return box.SetRelativeLocation(center);
                         })
                     .IsOk() &&
                 rig.world->FinishSpawning(actor.Value()).IsOk(),
             "floor was not made");
        return component.Value();
    }

    // 바닥을 지금 옮긴다(프레임 밖).
    void MoveFloorNow(double centerZ) noexcept {
        Need(rig.world
                 ->With<CollisionQueryBox>(floor,
                                           [&](CollisionQueryBox& box) noexcept {
                                               return box.SetRelativeLocation(
                                                   Vec3d(0.0, 0.0, centerZ));
                                           })
                 .IsOk(),
             "floor was not moved");
    }

    // 시스템 low의 효과를 만들고 자산이 준비된 뒤 frames번 tick한다.
    ObjectHandle Start(uint64 low, uint32 frames, bool solo = false) noexcept {
        const ObjectHandle component =
            rig.SpawnWith(SystemCookId(low), StringView(), [&](EffectComponent& effect) noexcept {
                if (solo) {
                    CHECK(effect.SetForceSolo(true));
                }
            });
        Need(rig.Settle(), "collision system did not load");
        for (uint32 frame = 0; frame < frames; ++frame) {
            Need(rig.Tick(), "world did not tick");
            Need(rig.Settle(), "loader did not settle");
        }

        return component;
    }

    // 슬롯 0 이미터 입자의 질의 속성이다(번호 시험 속성은 시스템에 있을 때만 읽는다).
    Array<QueryRow> Rows(ObjectHandle component) noexcept {
        Array<QueryRow> rows(rig.allocator);
        rig.On(component, [&](EffectComponent& effect) noexcept {
            const PlumeSystemInstance* instance = effect.Instance();
            const PlumeSystemRuntimeData* data = effect.SystemData().Get();
            Need(instance != nullptr && data != nullptr, "collision effect has no instance");
            const PlumeDataSetLayout& layout = data->compiled.emitters[0].particleLayout;
            const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
            Need(buffer != nullptr, "collision effect has no particles");
            auto ints = [&](StringView name) noexcept -> const int32* {
                auto found = layout.FindVariable(name);
                return found ? buffer->Int32Component(layout.Variable(found.Value()).int32Start)
                             : nullptr;
            };
            auto floats = [&](StringView name) noexcept -> uint32 {
                auto found = layout.FindVariable(name);
                Need(static_cast<bool>(found), "collision attribute is missing");
                return layout.Variable(found.Value()).floatStart;
            };
            const int32* syncValid = ints(SystemCookSyncValidName);
            const int32* queryId = ints(SystemCookQueryIdName);
            const int32* asyncValid = ints(SystemCookAsyncValidName);
            const int32* secondId = ints(SystemCookSecondQueryIdName);
            const int32* spawnId = ints(SystemCookSpawnQueryIdName);
            Need(syncValid != nullptr && queryId != nullptr && asyncValid != nullptr,
                 "collision attributes are missing");
            const uint32 syncPosition = floats(SystemCookSyncPositionName);
            const uint32 asyncPosition = floats(SystemCookAsyncPositionName);
            const uint32 friction = floats(SystemCookAsyncFrictionName);
            auto vector = [&](uint32 start, int32 row) noexcept {
                return Vec3(buffer->FloatComponent(start)[row],
                            buffer->FloatComponent(start + 1)[row],
                            buffer->FloatComponent(start + 2)[row]);
            };
            for (int32 row = 0; row < instance->Emitter(0).NumParticles(); ++row) {
                QueryRow value;
                value.syncValid = syncValid[row] != 0;
                value.syncPosition = vector(syncPosition, row);
                value.queryId = queryId[row];
                value.asyncValid = asyncValid[row] != 0;
                value.asyncPosition = vector(asyncPosition, row);
                value.asyncFriction = buffer->FloatComponent(friction)[row];
                value.secondQueryId = secondId != nullptr ? secondId[row] : 0;
                value.spawnQueryId = spawnId != nullptr ? spawnId[row] : 0;
                Need(rows.TryPushBack(value).IsOk(), "row was not kept");
            }
        });
        return rows;
    }

    CookLoadRig rig;
    FloorMover* mover = nullptr;
    ObjectHandle floor;
};

// 결과 행 수 요약이다: 갱신한 행(번호 있음), 동기 hit 행, 비동기 hit 행과 그 가운데 윗면이 topZ이고
// 바닥 재질 값인 행.
struct RowCounts {
    int32 updated = 0;
    int32 syncHits = 0;
    int32 syncOnTop = 0;
    int32 asyncHits = 0;
    int32 asyncOnTop = 0;
};

RowCounts Count(const Array<QueryRow>& rows, float topZ, float x = 0.0f) noexcept {
    RowCounts counts;
    for (const QueryRow& row : rows) {
        counts.updated += row.queryId != 0 ? 1 : 0;
        counts.syncHits += row.syncValid ? 1 : 0;
        counts.syncOnTop += row.syncValid && row.syncPosition == Vec3(0.0f, 0.0f, topZ) ? 1 : 0;
        counts.asyncHits += row.asyncValid ? 1 : 0;
        counts.asyncOnTop += row.asyncValid && row.asyncPosition == Vec3(x, 0.0f, topZ) &&
                                     row.asyncFriction == static_cast<float>(FloorFriction)
                                 ? 1
                                 : 0;
    }

    return counts;
}

// 지난 step에 질의를 쌓은 행 모두가 비동기 hit이고 결과가 topZ 윗면인가다. 방금 생긴 행은 갱신을
// 돌지 않아 번호가 0이고, 이번 step에 처음 갱신한 행(지난 step에 생긴 행 — 생성 수만큼)은 읽을
// 결과가 없다. 그래서 갱신한 행에서 비동기 hit를 빼면 생성 수다(결과를 잃은 행이 있으면 어긋난다).
bool AllAsyncOnTop(const Array<QueryRow>& rows, float topZ) noexcept {
    const RowCounts counts = Count(rows, topZ);
    return counts.asyncHits > 0 && counts.asyncOnTop == counts.asyncHits &&
           counts.updated - counts.asyncHits == LoadArraySpawnCount;
}

// 두 행 목록이 칸마다 같은가다(일시정지한 프레임은 입자를 바꾸지 않는다).
bool SameRows(const Array<QueryRow>& left, const Array<QueryRow>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const QueryRow& a = left[index];
        const QueryRow& b = right[index];
        if (a.syncValid != b.syncValid || a.syncPosition != b.syncPosition ||
            a.queryId != b.queryId || a.asyncValid != b.asyncValid ||
            a.asyncPosition != b.asyncPosition || a.asyncFriction != b.asyncFriction ||
            a.secondQueryId != b.secondQueryId || a.spawnQueryId != b.spawnQueryId) {
            return false;
        }
    }

    return true;
}

} // namespace

// 끝에서 끝: 쿠킹한 시스템의 동기 질의는 그 step의 바닥 윗면·재질이고, 비동기 질의는 다음 step에
// 같은 결과를 읽는다. 갱신을 두 번 이상 돈 행은 모두 비동기 hit다. CollisionQuery 경고가 없다.
TEST(PlumeCollisionQueryCook_EndToEnd) {
    PlumeCompilerTestLogs logs;
    LogInstallScope installed(logs.logs);
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    REQUIRE(scene.rig.IsActive(component));
    const Array<QueryRow> rows = scene.Rows(component);
    const RowCounts counts = Count(rows, FloorTopZ);
    CHECK(counts.updated > 0);
    CHECK(counts.syncHits == counts.updated);
    CHECK(counts.syncOnTop == counts.syncHits);
    CHECK(AllAsyncOnTop(rows, FloorTopZ));
    // 지난 step에 생긴 행만 비동기 결과가 없다(생성 수만큼).
    CHECK(counts.updated - counts.asyncHits == LoadArraySpawnCount);
    CHECK(logs.Count(LogLevel::Warning, "Plume CollisionQuery") == 0);
}

// 프레임 끝: 효과가 쌓은 질의는 그 프레임 PreRender priority 1 Tick 함수 뒤에 돈다. 그 Tick이 옮긴
// 바닥이 다음 프레임 결과에 남고(그 프레임의 동기 질의는 옮기기 전 바닥), 그 Tick이 파괴한 바닥은
// 파괴 정리 뒤라 맞지 않는다.
TEST(PlumeCollisionQueryCook_FrameEnd) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    scene.mover->action = FloorAction::Move;
    scene.mover->target = Vec3d(0.0, 0.0, LoweredCenterZ);
    REQUIRE(scene.rig.Tick());
    Array<QueryRow> rows = scene.Rows(component);
    CHECK(AllAsyncOnTop(rows, FloorTopZ));
    CHECK(Count(rows, FloorTopZ).syncOnTop == Count(rows, FloorTopZ).updated);

    REQUIRE(scene.rig.Tick());
    rows = scene.Rows(component);
    CHECK(AllAsyncOnTop(rows, LoweredTopZ));
    CHECK(Count(rows, LoweredTopZ).syncOnTop == Count(rows, LoweredTopZ).updated);

    scene.mover->action = FloorAction::Destroy;
    REQUIRE(scene.rig.Tick());
    rows = scene.Rows(component);
    CHECK(AllAsyncOnTop(rows, LoweredTopZ));
    REQUIRE(scene.rig.Tick());
    rows = scene.Rows(component);
    const RowCounts gone = Count(rows, LoweredTopZ);
    CHECK(gone.updated > 0);
    CHECK(gone.asyncHits == 0);
    CHECK(gone.syncHits == 0);
}

// solo 효과(SetForceSolo — solo 묶음)도 프레임 끝에 돈다(위와 같은 바닥 옮기기).
TEST(PlumeCollisionQueryCook_Solo) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames, true);
    bool solo = false;
    scene.rig.On(component,
                 [&](EffectComponent& effect) noexcept { solo = effect.RequiresSolo(); });
    REQUIRE(solo);
    scene.mover->action = FloorAction::Move;
    scene.mover->target = Vec3d(0.0, 0.0, LoweredCenterZ);
    REQUIRE(scene.rig.Tick());
    CHECK(AllAsyncOnTop(scene.Rows(component), FloorTopZ));
    REQUIRE(scene.rig.Tick());
    CHECK(AllAsyncOnTop(scene.Rows(component), LoweredTopZ));
}

// 여러 step: AdvanceSimulation(3)의 각 step은 앞 step이 쌓은 질의를 자기 앞 tick에서 돌려 읽는다
// (프레임 끝이 없어도 — PUD400, UE는 결과를 잃는다). 전진 전에 옮긴 바닥이 셋째 step 결과다.
// 일시정지한 프레임은 행을 바꾸지 않고, 그 뒤 다음 step이 지난 결과를 읽는다(그 step이 돈 것은
// 동기 질의가 일시정지 중에 올린 바닥을 맞힌 것으로 본다).
TEST(PlumeCollisionQueryCook_Steps) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    scene.MoveFloorNow(LoweredCenterZ);
    scene.rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.AdvanceSimulation(AdvanceSteps, static_cast<float>(LoadFrameSeconds)));
    });
    CHECK(AllAsyncOnTop(scene.Rows(component), LoweredTopZ));

    scene.MoveFloorNow(FloorCenterZ);
    REQUIRE(scene.rig.Tick());
    scene.rig.On(component,
                 [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); });
    const Array<QueryRow> beforePause = scene.Rows(component);
    for (uint32 frame = 0; frame < PausedFrames; ++frame) {
        REQUIRE(scene.rig.Tick());
    }

    CHECK(SameRows(scene.Rows(component), beforePause));
    scene.MoveFloorNow(RaisedCenterZ);
    scene.rig.On(component,
                 [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(false)); });
    REQUIRE(scene.rig.Tick());
    // 일시정지 전 프레임의 질의는 그 프레임 끝에 돌았다(옮기기 전 바닥). 이번 step의 동기 질의는
    // 올린 바닥이다.
    const Array<QueryRow> resumed = scene.Rows(component);
    CHECK(AllAsyncOnTop(resumed, FloorTopZ));
    const RowCounts raised = Count(resumed, RaisedTopZ);
    CHECK(raised.updated > 0);
    CHECK(raised.syncOnTop == raised.updated);
}

// 프레임 밖: World Tick 밖에서 전진한 step이 쌓은 질의는 다음 프레임의 앞 tick이 돌리고 그 step이
// 읽는다(전진 뒤에 옮긴 바닥이 결과다).
TEST(PlumeCollisionQueryCook_OutsideFrame) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    scene.rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.AdvanceSimulation(1, static_cast<float>(LoadFrameSeconds)));
    });
    scene.MoveFloorNow(RaisedCenterZ);
    REQUIRE(scene.rig.Tick());
    CHECK(AllAsyncOnTop(scene.Rows(component), RaisedTopZ));
}

// 번호: 한 step에서 생성 스크립트의 호출과 갱신 스크립트의 두 호출이 한 포트 데이터에 쌓은 번호는
// 겹치지 않고 1부터 빈틈없이 이어지며, 한 호출의 번호는 행 차례로 이어진다.
TEST(PlumeCollisionQueryCook_Numbering) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionNumbersLow, WarmFrames);
    const Array<QueryRow> rows = scene.Rows(component);
    Array<int32> seen(scene.rig.allocator);
    int32 firstLow = 0;
    int32 secondLow = 0;
    int32 previousFirst = 0;
    int32 previousSecond = 0;
    bool firstInOrder = true;
    bool secondInOrder = true;
    for (const QueryRow& row : rows) {
        if (row.queryId == 0) {
            // 지난 step에 생긴 행 — 생성 호출 번호만 이 step 것이다.
            REQUIRE(seen.TryPushBack(row.spawnQueryId));
            continue;
        }

        REQUIRE(seen.TryPushBack(row.queryId));
        REQUIRE(seen.TryPushBack(row.secondQueryId));
        firstLow = firstLow == 0 ? row.queryId : firstLow;
        secondLow = secondLow == 0 ? row.secondQueryId : secondLow;
        firstInOrder = firstInOrder && (previousFirst == 0 || row.queryId == previousFirst + 1);
        secondInOrder =
            secondInOrder && (previousSecond == 0 || row.secondQueryId == previousSecond + 1);
        previousFirst = row.queryId;
        previousSecond = row.secondQueryId;
    }

    REQUIRE(seen.Size() > 0);
    // 1..n이 한 번씩이다.
    bool complete = true;
    for (int32 id = 1; id <= static_cast<int32>(seen.Size()); ++id) {
        int32 times = 0;
        for (const int32 value : seen) {
            times += value == id ? 1 : 0;
        }

        complete = complete && times == 1;
    }

    CHECK(complete);
    CHECK(firstInOrder);
    CHECK(secondInOrder);
    CHECK(firstLow != secondLow);
}

// phase 옮기기(MoveInstance — 실효 phase를 늦춘다): 다른 묶음으로 옮겨도 포트 데이터가 그대로라 그
// 프레임 끝에 돈 결과(옮긴 바닥)를 다음 step이 읽는다.
TEST(PlumeCollisionQueryCook_MoveInstance) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    const uint32 before = EffectComponent::PhaseOfEffect(*scene.rig.world, component);
    scene.mover->action = FloorAction::Move;
    scene.mover->target = Vec3d(0.0, 0.0, LoweredCenterZ);
    REQUIRE(scene.rig.Tick());
    scene.rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetTickBehavior(EffectTickBehavior::ForceLast));
    });
    REQUIRE(scene.rig.Tick());
    CHECK(EffectComponent::PhaseOfEffect(*scene.rig.world, component) != before);
    CHECK(AllAsyncOnTop(scene.Rows(component), LoweredTopZ));
}

// LWC tile 옮김(Rebase 모드 — 기본): 쌓은 뒤 효과가 tile 둘 옮겨지면 결과 위치는 바뀐 tile
// 기준이다(질의는 쌓을 때의 World 위치 — 원점 바닥). 기본 문턱(PlumeDefaultLwcTileRecache)이 tile
// 둘이라 하나만 옮기면 다시 맞추지 않는다.
TEST(PlumeCollisionQueryCook_LwcRebase) {
    CollisionCookWorld scene;
    const ObjectHandle component = scene.Start(LoadCollisionLow, WarmFrames);
    scene.rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRelativeLocation(
            Vec3d(2.0 * static_cast<double>(PlumeLwcTileSize), 0.0, 0.0)));
    });
    REQUIRE(scene.rig.Tick());
    const Array<QueryRow> rows = scene.Rows(component);
    const RowCounts moved = Count(rows, FloorTopZ, -2.0f * PlumeLwcTileSize);
    CHECK(moved.asyncHits > 0);
    CHECK(moved.asyncOnTop == moved.asyncHits);
    // 옮긴 자리 아래에는 바닥이 없다(동기 질의는 hit 없음).
    CHECK(moved.syncHits == 0);
}

} // namespace rocks::plume_collision_query_cook_test

#endif
