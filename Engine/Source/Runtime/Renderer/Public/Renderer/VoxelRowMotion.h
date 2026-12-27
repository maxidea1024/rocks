#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDesc.h>

// 너무 빨리 움직여 voxel이 따라갈 수 없는 행을 가른다(Docs/Design/Renderer 36.8절). 한 프레임에
// 다시 만드는 페이지 수는 정해져 있으므로, 빠른 행의 voxel은 지난 자리에 남는다. 그 자리는 갱신
// 순서에 따라 프레임마다 달라져, 행을 따라가는 표면의 간접광이 깜빡인다. 그런 행은 voxel로 만들지
// 않는다.
//
// 사용 예(프레임마다, 움직였거나 IsFollowed인 행):
//   const uint32 frames = VoxelRowRefreshFrames(clipmap.PageCount(bounds), pagesPerFrame);
//   auto slow = motion.Follow(row, scene.Generation(row), localToWorld, localBounds, frames,
//                             settings.minVoxelSize);
//   if (slow && slow.Value()) {
//       // voxel로 만든다.
//   }
namespace rocks::render {

// 다시 만드는 동안 가장 세밀한 voxel 몇 개까지 어긋나도 되는가다.
inline constexpr double VoxelRowLagVoxels = 2.0;
// 쉬지 않고 이만큼 움직인 행만 빠른 행으로 본다(한 번 옮긴 것은 다시 만들면 된다).
inline constexpr uint32 VoxelRowMovingFrames = 4;
// 자세가 이만큼 이어서 그대로면 쉰 것이다. 그보다 짧게 멈춘 것은 움직이는 중이다: 게임이 그리는
// 것보다 드물게 자세를 바꾸는 행이 있다.
inline constexpr uint32 VoxelRowStillFrames = 4;
// 움직임을 재는 가장 긴 구간(프레임)이다.
inline constexpr uint32 VoxelRowMaxRefreshFrames = 128;
// 뺀 행이 다시 들어오기까지 가장 짧은 구간이다.
inline constexpr uint32 VoxelRowMinReturnFrames = 16;

// 두 자세 사이에서 local 상자의 점이 움직인 거리의 축별 최댓값이다(상자 전체의 위쪽 한계).
ROCKS_RENDERER_API double VoxelRowMovement(const Mat4d& from, const Mat4d& to,
                                           const RenderLocalBounds& local) noexcept;

// 행이 걸친 페이지를 모두 다시 만드는 데 걸리는 프레임 수다(VoxelRowMovingFrames 이상).
ROCKS_RENDERER_API uint32 VoxelRowRefreshFrames(uint32 pages, uint32 pagesPerFrame) noexcept;

class ROCKS_RENDERER_API VoxelRowMotion {
public:
    explicit VoxelRowMotion(Allocator& allocator) noexcept;

    // 본 행을 모두 잊는다.
    void Reset() noexcept;

    // 움직임을 재고 있는 행인가다. 아니면 멈춰 있는 동안 Follow를 부르지 않아도 된다.
    bool IsFollowed(uint32 row) const noexcept {
        return row < indices_.Size() && indices_[row] != NoState;
    }

    // 더는 voxel화하지 않는 행을 잊는다.
    void Forget(uint32 row) noexcept;

    // 이번 프레임의 자세를 보고, 이 행을 voxel로 만들지를 돌려준다. generation은 행을 쓰는
    // 인스턴스의 번호다(RenderScene::Generation — 다른 인스턴스가 행을 물려받으면 처음부터 잰다).
    // refreshFrames는 VoxelRowRefreshFrames, voxelSize는 가장 세밀한 voxel의 크기(cm)다. 오류: 할당
    // 실패(그 행은 재지 않는다).
    Result<bool> Follow(uint32 row, uint32 generation, const Mat4d& localToWorld,
                        const RenderLocalBounds& local, uint32 refreshFrames,
                        double voxelSize) noexcept;

private:
    static constexpr uint32 NoState = 0xFFFF'FFFFu;

    // 움직이는 행만 갖는다.
    struct State {
        // 움직임을 재기 시작한 자세와 지난 프레임의 자세다.
        Mat4d anchor;
        Mat4d last;
        uint32 generation = 0;
        uint32 age = 0;
        // 쉰 뒤로 자세가 바뀐 프레임 수와, 지금 이어서 그대로인 프레임 수다.
        uint32 moved = 0;
        uint32 still = 0;
        bool fast = false;
    };

    // 행마다의 states_ 번호다.
    Array<uint32> indices_;
    Array<State> states_;
    Array<uint32> free_;
};

} // namespace rocks::render
