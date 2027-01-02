// 편집기가 내보내기를 프레임마다 나아가게 하는 것의 시험이다(Docs/Design/Foliage 21.7절).
#include "PlantGraphEditorTestSupport.h"

#include "../Private/Export/PlantExportRun.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace PlantExportRunTests_cpp {

namespace {

using namespace rocks;
using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

using Kind = PlantExportRun::Kind;

struct RunBench {
    explicit RunBench(const char* tag) noexcept
        : scene(tag, "plant-export-run-engine"), session(scene.allocator),
          run(scene.allocator, scene.scene.session, session) {
        isReady = scene.ready && scene.Register() && scene.OpenNew() && AddPlant() &&
                  scene.Settle() &&
                  session
                      .Start(PlantGraphSession::MakePlan::CreateLambda(
                          [](PlantGraphPlan&, Array<PlantGraphProblem>&) noexcept {
                              return Result<void>::Success();
                          }))
                      .IsOk();
    }

    // 기본값으로 자란 나무를 Export 노드까지 잇는다.
    bool AddPlant() noexcept {
        if (!scene.AddFromMenu("Grower") || !scene.AddFromMenu("Mesh Builder") ||
            !scene.AddFromMenu("Export")) {
            return false;
        }

        const Guid builder = scene.FindNode("Plant.MeshBuilder");
        return scene.Connect(scene.FindNode("Plant.Grower"), PlantNodeOutputPin, builder,
                             "Skeleton") &&
               scene.Connect(builder, PlantNodeOutputPin, scene.FindNode("Plant.Export"), "Mesh");
    }

    // 끝날 때까지 프레임을 돌린다. 도는 동안 바뀐 횟수를 센다.
    uint32 Drive() noexcept {
        uint32 changes = 0;
        constexpr uint32 FrameLimit = 60000;
        for (uint32 frame = 0; frame < FrameLimit && run.IsRunning(); ++frame) {
            if (run.Update()) {
                ++changes;
            } else {
                platform::SleepFor(1);
            }
        }

        CHECK(!run.IsRunning());
        return changes;
    }

    bool HasMesh() noexcept {
        return !run.Items().IsEmpty() &&
               scene.scene.Entry(run.Items()[0].meshPath.View()) != nullptr;
    }

    PlantGraphEditorScene scene;
    PlantGraphSession session;
    PlantExportRun run;
    bool isReady = false;
};

} // namespace

// 검사는 아무것도 쓰지 않고, 쓰기는 잠금을 쥐고 쓴 뒤 놓는다.
TEST(PlantExportRun_ChecksThenWrites) {
    RunBench bench("plant-export-run");
    REQUIRE(bench.isReady);
    PlantExportRun& run = bench.run;
    CHECK(!run.IsRunning() && !run.Update() && run.Items().IsEmpty());
    REQUIRE(run.Start(Kind::Check, bench.scene.asset, {}));
    CHECK(run.IsRunning());
    CHECK(run.Start(Kind::Check, bench.scene.asset, {}).Error() == ErrorCode::Busy);
    CHECK(bench.Drive() > 2);
    REQUIRE(run.Items().Size() == 1 && run.Error() == ErrorCode::None);
    CHECK(run.Items()[0].state == PlantExportState::Planned && run.Items()[0].triangles > 0);
    CHECK(run.Items()[0].mesh.IsNull() && !bench.HasMesh());

    REQUIRE(run.Start(Kind::Write, bench.scene.asset, {}));
    CHECK(bench.scene.scene.session.BeginWrite().IsOk());
    (void)bench.Drive();
    REQUIRE(run.Items().Size() == 1);
    CHECK(run.Items()[0].state == PlantExportState::Written && !run.IsCancelled());
    CHECK(bench.HasMesh());

    // 같은 내용이면 다시 쓰지 않는다.
    REQUIRE(run.Start(Kind::Check, bench.scene.asset, {}));
    (void)bench.Drive();
    REQUIRE(run.Items().Size() == 1);
    CHECK(run.Items()[0].state == PlantExportState::Unchanged);
}

// 고르지 않은 노드는 쓰지 않는다.
TEST(PlantExportRun_LeavesNodesThatAreNotChosen) {
    RunBench bench("plant-export-run-chosen");
    REQUIRE(bench.isReady);
    const Guid other{1, 2};
    REQUIRE(bench.run.Start(Kind::Write, bench.scene.asset, {&other, 1}));
    (void)bench.Drive();
    REQUIRE(bench.run.Items().Size() == 1);
    CHECK(bench.run.Items()[0].state == PlantExportState::NotChosen && !bench.HasMesh());
}

// 취소하면 쓰지 않고 끝난다. 세션을 먼저 멈춘 뒤에도 끝낼 수 있다.
TEST(PlantExportRun_CancelsAndFinishes) {
    RunBench bench("plant-export-run-cancel");
    REQUIRE(bench.isReady);
    REQUIRE(bench.run.Start(Kind::Write, bench.scene.asset, {}));
    bench.run.Cancel();
    (void)bench.Drive();
    CHECK(bench.run.IsCancelled() && bench.run.Error() == ErrorCode::None && !bench.HasMesh());

    // 계산을 맡긴 채로 멈춘다.
    REQUIRE(bench.run.Start(Kind::Write, bench.scene.asset, {}));
    for (uint32 step = 0; step < 100 && bench.run.Update(); ++step) {
    }

    bench.session.Stop();
    bench.run.Finish();
    CHECK(!bench.run.IsRunning() && bench.run.IsCancelled() && !bench.HasMesh());

    // 멈춘 세션에서는 계산을 맡길 수 없다.
    REQUIRE(bench.run.Start(Kind::Check, bench.scene.asset, {}));
    (void)bench.Drive();
    CHECK(bench.run.Error() == ErrorCode::NotReady);
}

} // namespace PlantExportRunTests_cpp

#endif // ROCKS_WITH_EDITOR_DATA
