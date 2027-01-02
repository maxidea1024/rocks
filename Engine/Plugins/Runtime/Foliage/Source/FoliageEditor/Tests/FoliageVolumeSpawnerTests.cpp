// 숲을 심기 전의 물음과, 심는 동안 레벨을 고쳤을 때의 시험이다(Docs/Design/Foliage 13.8절, 13.11절
// FL5d). 되돌리기의 예산을 작게 잡아 늘 묻게 하므로, 어느 때에 고치는지가 정해져 있다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../FoliageTools/Tests/FoliageBaseTestSupport.h"
#include "../../FoliageTools/Tests/FoliageSpawnJobTestSupport.h"
#include "../Private/Volumes/FoliageSpawnReport.h"
#include "../Private/Volumes/FoliageSpawnWatcher.h"
#include "../Private/Volumes/FoliageVolumeSpawner.h"
#include "FoliageToolTestSupport.h"

#include <Foliage/FoliageSpawner.generated.h>
#include <Foliage/FoliageSpawner.h>
#include <Platform/Thread.h>

namespace rocks::test::foliage_volume_spawner_tests_file {

namespace {

using namespace rocks::test::foliage_tools_support;
using foliage_base::FeetOf;
using foliage_spawn_job::AddForestVolume;
using foliage_spawn_job::ForestSpawner;

constexpr double PlateHalf = 500.0;
// 식생 넷보다 많이 바꾸면 묻는다.
constexpr editor::TransactionLimits SmallLimits{.maxSnapshotBytes = 4 * sizeof(FoliageInstance)};

// 판 하나를 덮는 볼륨과 그것을 심는 쪽이다. 물음과 결과를 적는다.
struct SpawnerRig final : FoliageSpawnWatcher {
    explicit SpawnerRig(StrokeBench& bench) noexcept
        : editor(bench, SmallLimits), types(bench),
          spawner({.world = bench.Current(),
                   .history = editor.History(),
                   .opener = types,
                   .watcher = *this,
                   .canEditLevel =
                       Delegate<bool()>::CreateLambda([this]() noexcept { return canEditLevel; }),
                   .workers = {}}) {
        plate = bench.surface.AddPlate(0.0, 0.0, PlateHalf);
        volume =
            AddForestVolume(bench.Current(), Vec3d::Zero(), Vec3d(PlateHalf, PlateHalf, 100.0));
        types.Add(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
            type.initialSeedDensity = 8.0f;
            type.seedsPerStep = 0;
            type.collisionRadius = 5.0f;
            type.shadeRadius = 5.0f;
        });
        types.Add<FoliageSpawner>(ForestSpawner, [](FoliageSpawner& forest) noexcept {
            forest.tileSize = 1000.0f;
            forest.numUniqueTiles = 1;
            CHECK(forest.foliageTypes.TryEmplaceBack(FoliageAllocator()) &&
                  forest.foliageTypes[0].TryAssign(asset_test::FixedId(GrassType), StringView()));
        });
        REQUIRE(spawner.Attach() && bench.surface.rig.Settle());
    }

    void OnSpawnProgress(const FoliageSpawnProgress&) noexcept override {
    }

    void OnSpawnQuestion(usize count) noexcept override {
        ++questions;
        asked = count;
    }

    void OnSpawnEnded(const FoliageSpawnReport& report) noexcept override {
        ++ends;
        last = report;
    }

    void Respawn() noexcept {
        spawner.Respawn(Span<const ObjectHandle>(&volume, 1), 10000);
    }

    void Frame() noexcept {
        spawner.Tick();
        CHECK(editor.bench.surface.rig.Settle());
        platform::YieldThread();
    }

    // count번째 물음이 나올 때까지 돌린다.
    bool RunToQuestion(usize count) noexcept {
        for (int32 frame = 0; frame < MaxFrames && questions < count && spawner.IsRunning();
             ++frame) {
            Frame();
        }

        return questions == count && spawner.IsRunning();
    }

    bool RunToEnd() noexcept {
        for (int32 frame = 0; frame < MaxFrames && spawner.IsRunning(); ++frame) {
            Frame();
        }

        return !spawner.IsRunning();
    }

    // 식생이 있고 모두 높이 z에 서 있는지다.
    bool StandsAt(double z) noexcept {
        constexpr double Near = 0.5;
        const Array<Vec3d> feet = FeetOf(editor.Current(), AllKeys(editor.bench));
        for (const Vec3d& foot : feet) {
            if (!(foot.z > z - Near && foot.z < z + Near)) {
                return false;
            }
        }

        return !feet.IsEmpty();
    }

    static constexpr int32 MaxFrames = 20000;

    EditorRig editor;
    EditedTypes types;
    bool canEditLevel = true;
    ObjectHandle plate;
    ObjectHandle volume;
    usize questions = 0;
    usize asked = 0;
    usize ends = 0;
    FoliageSpawnReport last;
    FoliageVolumeSpawner spawner;
};

} // namespace

// 많이 바꾸면 심기 전에 묻는다. 그만두면 레벨도 기록도 그대로다. 바뀔 것이 없으면 묻지 않는다.
TEST(FoliageEditor_BigForestsAskFirst) {
    StrokeBench bench;
    SpawnerRig rig(bench);
    // 묻지 않았을 때의 답은 아무 일도 하지 않는다.
    rig.spawner.Continue();
    rig.Respawn();
    REQUIRE(rig.RunToQuestion(1));
    rig.Frame();
    CHECK(rig.questions == 1 && rig.spawner.IsRunning() && bench.CountAll() == 0);
    rig.spawner.Cancel();
    CHECK(!rig.spawner.IsRunning() && rig.ends == 1 && rig.last.error == ErrorCode::Cancelled);
    CHECK(bench.CountAll() == 0 && rig.editor.History().UndoCount() == 0);

    rig.Respawn();
    REQUIRE(rig.RunToQuestion(2));
    rig.spawner.Continue();
    REQUIRE(rig.RunToEnd());
    CHECK(rig.ends == 2 && rig.last.error == ErrorCode::None && rig.last.added == rig.asked);
    CHECK(bench.CountAll() == rig.asked && rig.editor.History().UndoCount() == 1);

    rig.Respawn();
    REQUIRE(rig.RunToEnd());
    CHECK(rig.questions == 2 && rig.last.kept == rig.asked && rig.last.added == 0);
    CHECK(rig.editor.History().UndoCount() == 1);
}

// 자리를 찾은 뒤에 땅을 되돌리거나 다시 하면 처음부터 다시 심는다. 값만 되돌린 것도 그렇다. 앞의
// 물음에 한 답은 듣지 않는다.
TEST(FoliageEditor_UndoStartsPlantingAgain) {
    StrokeBench bench;
    SpawnerRig rig(bench);
    rig.editor.ShiftOnce(rig.plate, Vec3d(0.0, 0.0, 20.0));
    rig.Respawn();
    REQUIRE(rig.RunToQuestion(1));
    REQUIRE(rig.editor.Undo());
    rig.spawner.Continue();
    REQUIRE(rig.RunToQuestion(2));
    CHECK(bench.CountAll() == 0);
    REQUIRE(rig.editor.Redo());
    rig.spawner.Continue();
    REQUIRE(rig.RunToQuestion(3));
    rig.spawner.Continue();
    REQUIRE(rig.RunToEnd());
    CHECK(rig.ends == 1 && rig.last.error == ErrorCode::None && rig.StandsAt(20.0));
    CHECK(rig.editor.Undo() && bench.CountAll() == 0);

    rig.Respawn();
    REQUIRE(rig.RunToQuestion(4));
    REQUIRE(rig.editor.Undo());
    REQUIRE(rig.RunToQuestion(5));
    rig.spawner.Continue();
    REQUIRE(rig.RunToEnd());
    CHECK(rig.StandsAt(0.0));
}

// 편집이 열려 있는 동안에는 심지 않는다. 닫았을 때 바뀐 것이 없으면 그대로 심고, 있으면 다시
// 묻는다.
TEST(FoliageEditor_PlantingWaitsForOpenEdits) {
    StrokeBench bench;
    SpawnerRig rig(bench);
    rig.Respawn();
    REQUIRE(rig.RunToQuestion(1));
    {
        editor::TransactionScope scope(rig.editor.History(), "Look");
        rig.spawner.Continue();
        rig.Frame();
        rig.Frame();
        CHECK(rig.spawner.IsRunning() && bench.CountAll() == 0);
    }

    REQUIRE(rig.RunToEnd());
    CHECK(rig.questions == 1 && rig.StandsAt(0.0));
    REQUIRE(rig.editor.Undo() && bench.CountAll() == 0);

    rig.Respawn();
    REQUIRE(rig.RunToQuestion(2));
    {
        editor::TransactionScope scope(rig.editor.History(), "Drag");
        rig.editor.Shift(rig.plate, Vec3d(0.0, 0.0, 10.0));
        rig.spawner.Continue();
        rig.Frame();
        CHECK(rig.spawner.IsRunning() && bench.CountAll() == 0);
    }

    REQUIRE(rig.RunToQuestion(3));
    rig.spawner.Continue();
    REQUIRE(rig.RunToEnd());
    CHECK(rig.StandsAt(10.0));
}

// 묻는 동안 레벨을 고칠 수 없게 되면 그만둔다.
TEST(FoliageEditor_LockedLevelEndsTheQuestion) {
    StrokeBench bench;
    SpawnerRig rig(bench);
    rig.Respawn();
    REQUIRE(rig.RunToQuestion(1));
    rig.canEditLevel = false;
    rig.spawner.Continue();
    rig.Frame();
    CHECK(!rig.spawner.IsRunning() && rig.last.error == ErrorCode::Cancelled);
    rig.Respawn();
    CHECK(!rig.spawner.IsRunning() && rig.ends == 1 && bench.CountAll() == 0);
}

} // namespace rocks::test::foliage_volume_spawner_tests_file
#endif
