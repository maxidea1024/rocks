#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VoxelRowTracker.h>
#include <TestSupport/Test.h>

// voxel화 행의 움직임 문턱 시험이다(Docs/Design/Renderer 36.7.3절 VC8c): 단계마다 voxel의 1/4,
// 회전의 끝점 움직임, 삭제·메시·층 바뀜이 옛 자리와 새 자리를 다시 만들게 하는지다.
using namespace rocks;

namespace voxel_row_tracker_tests_file {

namespace {

constexpr render::VoxelLayer Static = render::VoxelLayer::Static;
constexpr render::VoxelLayer Dynamic = render::VoxelLayer::Dynamic;
constexpr uint32 TestRow = 2;

// 단계 둘, 페이지 4³, voxel 10·20 cm(문턱 2.5·5 cm)다.
render::VoxelConeTracingSettings SmallSettings() noexcept {
    render::VoxelConeTracingSettings settings;
    settings.levels = 2;
    settings.pagesPerAxis = 4;
    settings.minVoxelSize = 10.0f;
    return settings;
}

// center에 놓인 반 크기 extent 상자다(회전은 z축 둘레 라디안).
render::VoxelRowPose Pose(const Vec3d& center, const Vec3d& extent, double yaw = 0.0,
                          render::VoxelLayer layer = Static) noexcept {
    render::VoxelRowPose pose;
    pose.localToWorld =
        MakeRotation(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), yaw)) * MakeTranslation(center);
    pose.bounds = render::VoxelBounds{center - extent, center + extent};
    pose.local.extent = extent;
    pose.mesh = render::RenderMeshId{SlotHandle{0, 1}};
    pose.sectionKey = 1;
    pose.layer = layer;
    return pose;
}

// 한 프레임: 점유를 갱신하고 행을 본 다음 dirty 페이지를 모두 꺼낸다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : clipmap(allocator), tracker(allocator), updates(allocator) {
    }

    bool Step(const render::VoxelRowPose* pose) noexcept {
        const render::VoxelOccupant occupants[] = {
            // 언제나 점유된 두 층의 배경이다(행이 떠난 페이지가 점유를 유지하게 한다).
            render::VoxelOccupant{Everything, 0, Static},
            render::VoxelOccupant{Everything, 1, Dynamic}};
        render::VoxelUpdateBudget budget;
        budget.pages = 1u << 20;
        budget.probes = 1u << 20;
        return clipmap.Update(Vec3d(0.0, 0.0, 0.0), occupants).IsOk() && Track(pose) &&
               clipmap.TakeUpdates(budget, nullptr, nullptr, updates).IsOk();
    }

    bool Track(const render::VoxelRowPose* pose) noexcept {
        tracker.BeginFrame();
        return tracker.Track(TestRow, pose, clipmap).IsOk();
    }

    // 층·단계의 갱신 페이지 수다.
    uint32 Count(render::VoxelLayer layer, uint32 level) const noexcept {
        uint32 count = 0;
        for (const render::VoxelPageUpdate& update : updates) {
            count += update.layer == layer && update.level == level ? 1u : 0u;
        }

        return count;
    }

    static constexpr render::VoxelBounds Everything{Vec3d(-1000.0, -1000.0, -1000.0),
                                                    Vec3d(1000.0, 1000.0, 1000.0)};
    render::VoxelClipmap clipmap;
    render::VoxelRowTracker tracker;
    Array<render::VoxelPageUpdate> updates;
};

} // namespace

// 작은 움직임은 단계마다 마지막으로 만든 자세에서 쌓여 문턱을 넘을 때만 그 단계를 다시 만든다.
TEST(VoxelRowTracker_MovementThresholdPerLevel) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.clipmap.Configure(SmallSettings()));
    const Vec3d extent(10.0, 10.0, 10.0);
    const auto at = [&](double x) noexcept { return Pose(Vec3d(x, 50.0, 50.0), extent); };
    render::VoxelRowPose pose = at(50.0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.tracker.IsTracked(TestRow) && scene.tracker.RowCount() == TestRow + 1);
    CHECK(!scene.tracker.IsTracked(0));
    CHECK(scene.updates.Size() == 256);

    pose = at(52.0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());
    pose = at(54.0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 0);
    pose = at(56.0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 0 && scene.Count(Static, 1) == 1);
    // 그대로면 다시 만들지 않는다.
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());

    // 페이지를 넘어가면 옛 페이지와 새 페이지를 모두 다시 만든다.
    pose = at(200.0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 2 && scene.Count(Static, 1) == 1);
    CHECK(scene.Count(Dynamic, 0) == 0 && scene.Count(Dynamic, 1) == 0);
}

// 회전은 상자 끝이 움직인 거리로 잰다: 같은 각도라도 긴 상자만 문턱을 넘는다.
TEST(VoxelRowTracker_RotationMovesTheEnds) {
    SystemAllocator allocator;
    constexpr double Yaw = 0.01;
    for (const bool isLong : {false, true}) {
        Scene scene(allocator);
        REQUIRE(scene.clipmap.Configure(SmallSettings()));
        const Vec3d extent(isLong ? 400.0 : 50.0, 1.0, 1.0);
        const Vec3d center(0.0, 50.0, 50.0);
        render::VoxelRowPose pose = Pose(center, extent);
        REQUIRE(scene.Step(&pose));
        pose = Pose(center, extent, Yaw);
        REQUIRE(scene.Step(&pose));
        // 끝점은 400 × 0.01 = 4 cm 움직인다(단계 0 문턱 2.5 cm만 넘는다).
        CHECK((scene.Count(Static, 0) != 0) == isLong);
        CHECK(scene.Count(Static, 1) == 0);
    }
}

// 정점이 바뀌면 자리가 그대로여도 다시 만든다. 조금씩 움직이던 행도 만든 자리를 지운다.
TEST(VoxelRowTracker_ChangedVerticesAreRemade) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.clipmap.Configure(SmallSettings()));
    const Vec3d extent(10.0, 10.0, 10.0);
    render::VoxelRowPose pose = Pose(Vec3d(50.0, 50.0, 50.0), extent);
    pose.vertexFrame = 7;
    REQUIRE(scene.Step(&pose));
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());
    pose.vertexFrame = 8;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 1);

    pose.localToWorld = Pose(Vec3d(51.0, 50.0, 50.0), extent).localToWorld;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());
    pose.vertexFrame = 9;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 1);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());
}

// 사라지거나 메시·section·층이 바뀐 행은 바로 다시 만든다. 층이 바뀌면 옛 층과 새 층 모두다.
TEST(VoxelRowTracker_RemovalAndReplacement) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.clipmap.Configure(SmallSettings()));
    const Vec3d extent(10.0, 10.0, 10.0);
    render::VoxelRowPose pose = Pose(Vec3d(50.0, 50.0, 50.0), extent);
    REQUIRE(scene.Step(&pose));
    // 문턱 아래로 움직여 단계마다의 자세가 생긴 뒤에도 만든 자리를 지운다.
    pose = Pose(Vec3d(51.0, 50.0, 50.0), extent);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());

    pose.mesh = render::RenderMeshId{SlotHandle{1, 1}};
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 1);
    pose.sectionKey = 2;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 1);
    pose.layer = Dynamic;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Dynamic, 0) == 1);
    REQUIRE(scene.Step(nullptr));
    CHECK(scene.Count(Static, 0) == 0 && scene.Count(Dynamic, 0) == 1 &&
          scene.Count(Dynamic, 1) == 1);
    CHECK(!scene.tracker.IsTracked(TestRow));
    REQUIRE(scene.Step(nullptr));
    CHECK(scene.updates.IsEmpty());
    scene.tracker.Reset();
    CHECK(scene.tracker.RowCount() == 0);
}

// 머티리얼 값이 바뀌면 다시 만들되, 프레임마다 바뀌면 VoxelRowMaterialInterval 프레임에 한 번이다.
// 미룬 변경은 잊지 않는다.
TEST(VoxelRowTracker_MaterialChangesAreRateLimited) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.clipmap.Configure(SmallSettings()));
    const Vec3d extent(10.0, 10.0, 10.0);
    render::VoxelRowPose pose = Pose(Vec3d(50.0, 50.0, 50.0), extent);
    REQUIRE(scene.Step(&pose));

    // 첫 변경은 바로다.
    pose.materialKey = 1;
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && scene.Count(Static, 1) == 1);
    CHECK(!scene.tracker.MaterialPending(TestRow));

    uint32 rebuilt = 0;
    for (uint32 frame = 1; frame < render::VoxelRowMaterialInterval; ++frame) {
        pose.materialKey = 1 + frame;
        // 문턱 아래로 움직여도 미룬 변경을 잊지 않는다.
        pose.localToWorld = MakeTranslation(Vec3d(50.0 + 0.01 * frame, 50.0, 50.0));
        REQUIRE(scene.Step(&pose));
        rebuilt += scene.updates.IsEmpty() ? 0u : 1u;
        CHECK(scene.tracker.MaterialPending(TestRow));
    }

    CHECK(rebuilt == 0);
    REQUIRE(scene.Step(&pose));
    CHECK(scene.Count(Static, 0) == 1 && !scene.tracker.MaterialPending(TestRow));
    REQUIRE(scene.Step(&pose));
    CHECK(scene.updates.IsEmpty());
}

TEST(VoxelRowTracker_FlagsFollowTheIndirectLightingSettings) {
    CHECK(render::IsVoxelizedFlags(render::RenderInstanceVisible));
    CHECK(!render::IsVoxelizedFlags(0));
    CHECK(render::IsVoxelizedFlags(render::RenderInstanceIndirectWhileHidden));
    CHECK(!render::IsVoxelizedFlags(render::RenderInstanceVisible |
                                    render::RenderInstanceNoDynamicIndirect));
    CHECK(!render::IsVoxelizedFlags(render::RenderInstanceIndirectWhileHidden |
                                    render::RenderInstanceNoDynamicIndirect));
}

} // namespace voxel_row_tracker_tests_file
