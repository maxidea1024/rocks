#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/VoxelRowMotion.h>
#include <TestSupport/Test.h>

// voxel이 따라갈 수 없는 행을 가르는 시험이다(Docs/Design/Renderer 36.8절): 이어서 빨리 움직이는
// 행만 빠지고, 한 번 옮긴 행과 제자리에서 흔들리는 행은 남으며, 멈추면 돌아오는지다.
using namespace rocks;

namespace voxel_row_motion_tests_file {

namespace {

constexpr uint32 TestRow = 3;
constexpr uint32 Frames = 8;
constexpr double VoxelSize = 50.0;

struct Mover {
    explicit Mover(Allocator& allocator) noexcept : motion(allocator) {
        local.extent = Vec3d(100.0, 100.0, 100.0);
    }

    // x에 놓고 voxel로 만드는지를 본다.
    bool At(double x) noexcept {
        return Pose(MakeTranslation(Vec3d(x, 0.0, 0.0)));
    }

    bool Pose(const Mat4d& pose) noexcept {
        auto slow = motion.Follow(TestRow, generation, pose, local, Frames, VoxelSize);
        return slow && slow.Value();
    }

    render::VoxelRowMotion motion;
    render::RenderLocalBounds local;
    uint32 generation = 1;
};

} // namespace

TEST(VoxelRowMotion_FastRowLeavesAndReturns) {
    SystemAllocator allocator;
    Mover mover(allocator);
    // 프레임마다 45 cm다. 100 cm를 넘고 네 프레임을 이어 움직이면 빠진다.
    CHECK(mover.At(0.0));
    CHECK(mover.At(45.0));
    CHECK(mover.At(90.0));
    CHECK(!mover.At(135.0));
    double x = 135.0;
    for (uint32 frame = 0; frame < 100; ++frame) {
        x += 45.0;
        CHECK(!mover.At(x));
    }

    // 멈춘 뒤 두 배의 구간이 지나야 돌아온다.
    uint32 waited = 0;
    while (waited < 100 && !mover.At(x)) {
        ++waited;
    }

    CHECK(waited >= 2 * Frames - 3);
    CHECK(waited < 2 * Frames + render::VoxelRowMovingFrames);
    CHECK(mover.At(x));
}

TEST(VoxelRowMotion_SingleMoveStays) {
    SystemAllocator allocator;
    Mover mover(allocator);
    CHECK(mover.At(0.0));
    // 멈춘 행은 잊는다(렌더러는 잊은 행을 다시 움직일 때까지 묻지 않는다).
    uint32 frame = 0;
    for (; frame < 3 * Frames && mover.motion.IsFollowed(TestRow); ++frame) {
        CHECK(mover.At(5000.0));
    }

    CHECK(!mover.motion.IsFollowed(TestRow));
    CHECK(frame <= 2 * Frames);
}

TEST(VoxelRowMotion_SlowAfterTeleportStays) {
    SystemAllocator allocator;
    Mover mover(allocator);
    CHECK(mover.At(0.0));
    CHECK(mover.At(1.0));
    for (uint32 frame = 0; frame < render::VoxelRowStillFrames; ++frame) {
        CHECK(mover.At(1.0));
    }

    // 쉬다가 멀리 옮긴 뒤 프레임마다 1 cm씩 간다.
    for (uint32 frame = 0; frame < 100; ++frame) {
        CHECK(mover.At(5000.0 + static_cast<double>(frame)));
    }
}

TEST(VoxelRowMotion_SparsePosesLeave) {
    SystemAllocator allocator;
    Mover mover(allocator);
    // 게임이 두 프레임마다 자세를 바꾼다.
    bool slow = true;
    for (uint32 frame = 0; frame < 20; ++frame) {
        slow = mover.At(100.0 * static_cast<double>(frame / 2));
    }

    CHECK(!slow);
}

TEST(VoxelRowMotion_NewInstanceStartsAgain) {
    SystemAllocator allocator;
    Mover mover(allocator);
    for (uint32 frame = 0; frame < 10; ++frame) {
        (void)mover.At(200.0 * static_cast<double>(frame));
    }

    CHECK(!mover.At(2000.0));
    // 빠른 인스턴스가 사라진 행을 서 있는 인스턴스가 물려받았다.
    mover.generation = 2;
    CHECK(mover.At(0.0));
    CHECK(mover.At(0.0));
}

TEST(VoxelRowMotion_SwayStays) {
    SystemAllocator allocator;
    Mover mover(allocator);
    for (uint32 frame = 0; frame < 200; ++frame) {
        CHECK(mover.At(frame % 2 == 0 ? 0.0 : 30.0));
    }
}

TEST(VoxelRowMotion_SpinningEndsLeave) {
    SystemAllocator allocator;
    Mover mover(allocator);
    mover.local.extent = Vec3d(400.0, 20.0, 20.0);
    bool slow = true;
    for (uint32 frame = 0; frame < 20; ++frame) {
        slow = mover.Pose(MakeRotation(
            Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.4 * static_cast<double>(frame))));
    }

    CHECK(!slow);
}

TEST(VoxelRowMotion_ForgottenRowsStartAgain) {
    SystemAllocator allocator;
    Mover mover(allocator);
    for (uint32 frame = 0; frame < 10; ++frame) {
        (void)mover.At(200.0 * static_cast<double>(frame));
    }

    CHECK(!mover.At(2000.0));
    mover.motion.Forget(TestRow);
    CHECK(!mover.motion.IsFollowed(TestRow));
    CHECK(mover.At(2200.0));
    mover.motion.Reset();
    CHECK(!mover.motion.IsFollowed(TestRow));
}

TEST(VoxelRowMotion_RefreshFrames) {
    CHECK(render::VoxelRowRefreshFrames(0, 8) == render::VoxelRowMovingFrames);
    CHECK(render::VoxelRowRefreshFrames(65, 8) == 9);
    CHECK(render::VoxelRowRefreshFrames(1u << 20, 8) == render::VoxelRowMaxRefreshFrames);
    CHECK(render::VoxelRowRefreshFrames(10, 0) == 10);
}

} // namespace voxel_row_motion_tests_file
