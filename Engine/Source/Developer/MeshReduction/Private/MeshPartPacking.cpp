#include "MeshPartPacking.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::mesh_reduction {
namespace {

namespace mesh_part_packing {

// 칸의 크기는 가장 큰 칸을 이만큼까지 반씩 나눈 것이다. 가장 작은 칸은 가장 큰 칸의 1/1024이다.
constexpr uint32 SizeLevels = 10;
constexpr uint32 AxisUnits = 1u << SizeLevels;
// 조각의 가장 긴 변에 견준 칸의 크기다. 1보다 커서 이웃 칸의 정점과 겹치지 않는다.
constexpr double CellMargin = 1.25;

struct PartBox {
    Vec3 low =
        Vec3(NumericLimits<float>::Max(), NumericLimits<float>::Max(), NumericLimits<float>::Max());
    Vec3 high = Vec3(-NumericLimits<float>::Max(), -NumericLimits<float>::Max(),
                     -NumericLimits<float>::Max());
    uint32 level = 0;

    void Add(const Vec3& position) noexcept {
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    double Extent() const noexcept {
        const Vec3d size = Vec3d(high) - Vec3d(low);
        return math::Max(size.x, math::Max(size.y, size.z));
    }

    Vec3d Center() const noexcept {
        return (Vec3d(low) + Vec3d(high)) * 0.5;
    }
};

// 조각이 들어가는 가장 작은 칸의 단계다.
uint32 LevelOf(double extent, double largest) noexcept {
    uint32 level = 0;
    while (level < SizeLevels && extent * 2.0 <= largest) {
        extent *= 2.0;
        ++level;
    }

    return level;
}

// 자리 번호의 bit를 세 축에 번갈아 나눈 칸의 좌표다. 큰 칸부터 차례로 놓으면 작은 칸이 빈틈없이
// 이어진다.
Vec3d CellCorner(uint64 code) noexcept {
    uint32 axes[3] = {};
    for (uint32 bit = 0; code != 0; ++bit, code >>= 3) {
        for (uint32 axis = 0; axis < 3; ++axis) {
            axes[axis] |= static_cast<uint32>((code >> axis) & 1) << bit;
        }
    }

    return Vec3d(axes[0], axes[1], axes[2]);
}

} // namespace mesh_part_packing

} // namespace

Result<void> MeshPartPacking::Pack(const MeshPartOrder& parts, Span<Vec3> positions) noexcept {
    using namespace mesh_part_packing;
    original_.Clear();
    packed_.Clear();
    const Span<const uint32> ranks = parts.PartRanks();
    if (ranks.IsEmpty()) {
        return Result<void>::Success();
    }

    vertexParts_ = parts.VertexParts();
    Array<PartBox> boxes(offsets_.GetAllocator());
    Array<uint32> order(offsets_.GetAllocator());
    if (!boxes.TryResize(ranks.Size()) || !order.TryResize(ranks.Size()) ||
        !offsets_.TryResize(ranks.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    PartBox whole;
    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        whole.Add(positions[vertex]);
        if (vertexParts_[vertex] != MeshPartOrder::NoPart) {
            boxes[vertexParts_[vertex]].Add(positions[vertex]);
        }
    }

    double largest = 0.0;
    for (const PartBox& box : boxes) {
        largest = math::Max(largest, box.Extent());
    }

    if (largest <= 0.0) {
        return Result<void>::Success();
    }

    for (uint32 part = 0; part < boxes.Size(); ++part) {
        boxes[part].level = LevelOf(boxes[part].Extent(), largest);
        order[part] = part;
    }

    // 큰 칸부터 놓는다. 크기가 같은 조각은 섞은 차례다. 그래야 자리에 따라 남는 반올림의 차이도 한
    // 쪽에 몰리지 않는다.
    algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
        return boxes[left].level != boxes[right].level ? boxes[left].level < boxes[right].level
                                                       : ranks[left] < ranks[right];
    });
    const double unit = largest * CellMargin / AxisUnits;
    double packedExtent = 0.0;
    uint64 code = 0;
    for (const uint32 part : order) {
        const uint32 side = AxisUnits >> boxes[part].level;
        const Vec3d corner = CellCorner(code);
        code += static_cast<uint64>(side) * side * side;
        offsets_[part] = (corner + Vec3d(side * 0.5, side * 0.5, side * 0.5)) * unit;
        packedExtent = math::Max(
            packedExtent, (math::Max(corner.x, math::Max(corner.y, corner.z)) + side) * unit);
    }

    if (packedExtent >= whole.Extent()) {
        return Result<void>::Success();
    }

    if (!original_.TryAppend(Span<const Vec3>(positions)) || !packed_.TryResize(positions.Size())) {
        original_.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 뒤집어 놓아 작은 조각을 좌표가 작은 쪽에 둔다. 좌표가 작을수록 float가 촘촘하다.
    for (uint32 part = 0; part < boxes.Size(); ++part) {
        offsets_[part] =
            Vec3d(packedExtent, packedExtent, packedExtent) - offsets_[part] - boxes[part].Center();
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const uint32 part = vertexParts_[vertex];
        // 쓰이지 않는 정점은 어느 칸의 정점과도 겹치지 않는 귀퉁이에 둔다.
        positions[vertex] = part == MeshPartOrder::NoPart
                                ? Vec3()
                                : Vec3(Vec3d(positions[vertex]) + offsets_[part]);
        packed_[vertex] = positions[vertex];
    }

    return Result<void>::Success();
}

void MeshPartPacking::Unpack(Span<Vec3> positions) noexcept {
    for (usize vertex = 0; vertex < packed_.Size(); ++vertex) {
        const bool moved =
            platform::MemoryCompare(&positions[vertex], &packed_[vertex], sizeof(Vec3)) != 0;
        positions[vertex] = moved ? Vec3(Vec3d(positions[vertex]) - offsets_[vertexParts_[vertex]])
                                  : original_[vertex];
    }
}

} // namespace rocks::mesh_reduction
