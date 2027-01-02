#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class DynamicMesh;
class MeshOperationStop;
class MeshSurfaceTree;

// 메시의 겉면과 안을 칸으로 나눈 격자다(Docs/Design/MeshModeling 5.3절 — UE FOccupancyGrid3).
// 본에서 칸까지, 메시 안을 지나는 거리를 센다. 겉면이 지나는 칸과 안의 칸만 번호를 갖는다.
//
// 사용 예:
//   SkinVoxels voxels(allocator);
//   if (auto built = voxels.Build(mesh, positions, 128, stop); !built) { return built; }
//   voxels.Spread(start, ends, farthest, distances, stop);   // 본마다
//   const float distance = distances[voxels.SlotOf(position)];
class SkinVoxels {
public:
    // 이보다 칸이 많으면 만들지 않는다.
    static constexpr usize MaxCells = usize{1} << 28;
    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    explicit SkinVoxels(Allocator& allocator) noexcept
        : states_(allocator), slots_(allocator), cells_(allocator), queue_(allocator),
          waits_(allocator) {
    }

    // positions(정점 번호로 찾는다)에 놓은 mesh의 가장 긴 변을 resolution개로 나눈다. 크기가 없는
    // 메시에는 쓰지 않는다. stop이 참이 되면 성공으로 돌아오고 격자는 쓸 수 없다. 오류: 칸이
    // MaxCells보다 많으면 CapacityExceeded, 할당 실패.
    Result<void> Build(const DynamicMesh& mesh, Span<const Vec3d> positions, uint32 resolution,
                       const MeshOperationStop& stop) noexcept;

    // 번호가 있는 칸의 수다.
    uint32 SlotCount() const noexcept {
        return static_cast<uint32>(cells_.Size());
    }
    // point가 든 칸의 번호다. 밖의 칸이면 NoSlot이다.
    uint32 SlotOf(const Vec3d& point) const noexcept;
    // 번호가 slot인 칸의 가운데다.
    Vec3d Center(uint32 slot) const noexcept {
        return CenterOf(cells_[slot]);
    }

    // start에서 ends까지의 선분들이 지나는 칸에서 시작해, 칸마다 메시 안을 지나는 거리를
    // distances에 쓴다(칸 번호로 찾고 길이는 SlotCount). 닿지 못한 칸은 farthest다. stop이 참이
    // 되면 도중에 돌아온다.
    void Spread(const Vec3d& start, Span<const Vec3d> ends, float farthest, Span<float> distances,
                const MeshOperationStop& stop) noexcept;

private:
    enum class State : uint8 {
        Unknown,
        Surface,
        Inside,
        Outside,
        // 안팎이 바뀌는 자리를 따라가는 차례에 든 것이다.
        InsideFront,
        OutsideFront
    };

    struct Cell {
        int32 x = 0;
        int32 y = 0;
        int32 z = 0;
    };

    static bool IsInside(State state) noexcept {
        return state == State::Inside || state == State::InsideFront;
    }

    usize IndexOf(const Cell& cell) const noexcept {
        return static_cast<usize>(cell.x) +
               static_cast<usize>(counts_.x) *
                   (static_cast<usize>(cell.y) +
                    static_cast<usize>(counts_.y) * static_cast<usize>(cell.z));
    }
    Cell CellAt(usize index) const noexcept;
    Cell CellOf(const Vec3d& point) const noexcept;
    Vec3d CenterOf(const Cell& cell) const noexcept;
    Vec3d CenterOf(uint32 index) const noexcept {
        return CenterOf(CellAt(index));
    }
    bool Contains(const Cell& cell) const noexcept;
    // 가장자리의 칸인가다. 메시는 그 안쪽에만 있다.
    bool IsEdge(const Cell& cell) const noexcept;

    Result<void> MarkSurface(const DynamicMesh& mesh, Span<const Vec3d> positions,
                             const MeshOperationStop& stop) noexcept;
    Result<void> FindSides(const MeshSurfaceTree& tree, const MeshOperationStop& stop) noexcept;
    Result<void> NumberCells() noexcept;
    bool IsInsideMesh(const MeshSurfaceTree& tree, const Cell& cell) const noexcept;
    void Seed(const Cell& cell, Span<float> distances) noexcept;
    void Reach(uint32 slot, float distance, Span<float> distances) noexcept;

    Array<State> states_;
    Array<uint32> slots_;
    // 번호마다 칸의 자리다.
    Array<uint32> cells_;
    // Spread가 볼 칸들이다. 둥글게 쓰고, 한 칸은 한 번만 든다.
    Array<uint32> queue_;
    Array<uint8> waits_;
    usize queueFirst_ = 0;
    usize queueCount_ = 0;
    Vec3d origin_{};
    double size_ = 1.0;
    Cell counts_{};
};

} // namespace rocks
