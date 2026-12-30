#include <Renderer/VoxelRowMotion.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

double VoxelRowMovement(const Mat4d& from, const Mat4d& to,
                        const RenderLocalBounds& local) noexcept {
    const Vec3d center = to.TransformPoint(local.center) - from.TransformPoint(local.center);
    const Vec3d x =
        to.TransformVector(Vec3d(1.0, 0.0, 0.0)) - from.TransformVector(Vec3d(1.0, 0.0, 0.0));
    const Vec3d y =
        to.TransformVector(Vec3d(0.0, 1.0, 0.0)) - from.TransformVector(Vec3d(0.0, 1.0, 0.0));
    const Vec3d z =
        to.TransformVector(Vec3d(0.0, 0.0, 1.0)) - from.TransformVector(Vec3d(0.0, 0.0, 1.0));
    const auto along = [&local](double c, double ax, double ay, double az) noexcept {
        return math::Abs(c) + math::Abs(ax) * local.extent.x + math::Abs(ay) * local.extent.y +
               math::Abs(az) * local.extent.z;
    };
    return math::Max(math::Max(along(center.x, x.x, y.x, z.x), along(center.y, x.y, y.y, z.y)),
                     along(center.z, x.z, y.z, z.z));
}

uint32 VoxelRowRefreshFrames(uint32 pages, uint32 pagesPerFrame) noexcept {
    const uint32 perFrame = math::Max(pagesPerFrame, 1u);
    return math::Clamp(pages / perFrame + (pages % perFrame != 0 ? 1u : 0u), VoxelRowMovingFrames,
                       VoxelRowMaxRefreshFrames);
}

VoxelRowMotion::VoxelRowMotion(Allocator& allocator) noexcept
    : indices_(allocator), states_(allocator), free_(allocator) {
}

void VoxelRowMotion::Reset() noexcept {
    indices_.Clear();
    states_.Clear();
    free_.Clear();
}

void VoxelRowMotion::Forget(uint32 row) noexcept {
    if (!IsFollowed(row)) {
        return;
    }

    // Follow가 자리를 미리 잡아 두어 실패하지 않는다.
    (void)free_.TryPushBack(indices_[row]);
    indices_[row] = NoState;
}

Result<bool> VoxelRowMotion::Follow(uint32 row, uint32 generation, const Mat4d& localToWorld,
                                    const RenderLocalBounds& local, uint32 refreshFrames,
                                    double voxelSize) noexcept {
    if (IsFollowed(row) && states_[indices_[row]].generation != generation) {
        Forget(row);
    }

    if (!IsFollowed(row)) {
        const usize first = indices_.Size();
        if (row >= first) {
            if (auto sized = indices_.TryResize(static_cast<usize>(row) + 1); !sized) {
                return Result<bool>::Failure(sized.Error());
            }

            for (usize index = first; index < indices_.Size(); ++index) {
                indices_[index] = NoState;
            }
        }

        uint32 place = static_cast<uint32>(states_.Size());
        if (!free_.IsEmpty()) {
            place = free_.TryPopBack().Value();
        } else {
            if (auto reserved = free_.TryEnsureCapacity(states_.Size() + 1); !reserved) {
                return Result<bool>::Failure(reserved.Error());
            }

            if (auto pushed = states_.TryPushBack(State{}); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        State& made = states_[place];
        made = State{};
        made.anchor = localToWorld;
        made.last = localToWorld;
        made.generation = generation;
        // 지난 자세는 모르지만 움직인 행이라 부른 것이다.
        made.moved = 1;
        indices_[row] = place;
        return Result<bool>::Success(true);
    }

    State& state = states_[indices_[row]];
    ++state.age;
    const auto restart = [&state, &localToWorld]() noexcept {
        state.anchor = localToWorld;
        state.age = 0;
    };
    if (!(state.last == localToWorld)) {
        // 쉬다가 처음 움직인 거리는 세지 않는다: 멀리 옮긴 뒤 천천히 움직이는 행은 빠른 행이
        // 아니다.
        if (state.moved == 0 && !state.fast) {
            restart();
        }

        state.moved = math::Min(state.moved + 1u, VoxelRowMovingFrames);
        state.still = 0;
        state.last = localToWorld;
    } else if (++state.still >= VoxelRowStillFrames) {
        state.moved = 0;
        state.still = VoxelRowStillFrames;
    }

    const bool strayed =
        VoxelRowMovement(state.anchor, localToWorld, local) > VoxelRowLagVoxels * voxelSize;
    if (state.fast) {
        // 두 배의 구간을 견뎌야 돌아온다: 문턱 근처의 속도에서 들락거리지 않는다.
        if (strayed) {
            restart();
        } else if (state.age >= math::Max(2u * refreshFrames, VoxelRowMinReturnFrames)) {
            state.fast = false;
            restart();
        }

        return Result<bool>::Success(!state.fast);
    }

    if (strayed && state.moved >= VoxelRowMovingFrames) {
        state.fast = true;
        restart();
        return Result<bool>::Success(false);
    }

    if (state.age >= refreshFrames) {
        restart();
        if (state.moved == 0) {
            Forget(row);
        }
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::render
