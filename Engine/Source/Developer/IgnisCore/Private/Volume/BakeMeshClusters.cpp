#include "BakeMeshClusters.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace BakeMeshClusters_cpp {

// 삼각형의 자리를 축마다 이만큼의 칸으로 나눈다.
constexpr uint32 AxisBits = 10;
constexpr double LastCell = (1u << AxisBits) - 1;

// 값의 bit 사이에 0을 둘씩 넣는다.
uint32 SpreadBits(uint32 value) noexcept {
    uint32 out = 0;
    for (uint32 bit = 0; bit < AxisBits; ++bit) {
        out |= (value >> bit & 1u) << (bit * 3);
    }

    return out;
}

uint32 CellOf(double value, double low, double high) noexcept {
    return high > low ? static_cast<uint32>(
                            math::Clamp((value - low) / (high - low) * LastCell, 0.0, LastCell))
                      : 0;
}

void AddTriangle(BakeBox& box, const BakeMesh& mesh, uint32 firstIndex) noexcept {
    for (uint32 corner = 0; corner < 3; ++corner) {
        box.Add(Vec3d(mesh.positions[mesh.indices[firstIndex + corner]]));
    }
}

// 세 축의 칸을 섞은 번호다. 가까운 삼각형의 번호가 가깝다.
uint32 PlaceOf(const BakeBox& section, const BakeMesh& mesh, uint32 firstIndex) noexcept {
    BakeBox box;
    AddTriangle(box, mesh, firstIndex);
    const Vec3d center = (box.low + box.high) * 0.5;
    return SpreadBits(CellOf(center.x, section.low.x, section.high.x)) |
           SpreadBits(CellOf(center.y, section.low.y, section.high.y)) << 1 |
           SpreadBits(CellOf(center.z, section.low.z, section.high.z)) << 2;
}

} // namespace BakeMeshClusters_cpp

ErrorCode BakeMeshClusters::Build(const BakeMesh& mesh) noexcept {
    using namespace BakeMeshClusters_cpp;
    clusters_.Clear();
    triangles_.Clear();
    sections_.Clear();
    if (!sections_.TryPushBack(0u)) {
        return ErrorCode::OutOfMemory;
    }

    // 높은 32 bit가 자리, 낮은 32 bit가 첫 색인이다. 자리가 같으면 색인 순서다.
    Array<uint64> order(triangles_.GetAllocator());
    for (const BakeMeshSection& section : mesh.sections) {
        BakeBox box;
        for (uint32 index = 0; index < section.triangleCount; ++index) {
            AddTriangle(box, mesh, section.firstIndex + index * 3);
        }

        if (!order.TryResize(section.triangleCount)) {
            return ErrorCode::OutOfMemory;
        }

        for (uint32 index = 0; index < section.triangleCount; ++index) {
            const uint32 first = section.firstIndex + index * 3;
            order[index] = uint64{PlaceOf(box, mesh, first)} << 32 | first;
        }

        algo::Sort(order.View());
        for (uint32 first = 0; first < section.triangleCount; first += BakeClusterTriangles) {
            BakeMeshCluster cluster;
            cluster.first = static_cast<uint32>(triangles_.Size());
            cluster.count = math::Min(BakeClusterTriangles, section.triangleCount - first);
            for (uint32 index = 0; index < cluster.count; ++index) {
                const uint32 triangle = static_cast<uint32>(order[first + index]);
                AddTriangle(cluster.box, mesh, triangle);
                if (!triangles_.TryPushBack(triangle)) {
                    return ErrorCode::OutOfMemory;
                }
            }

            if (!clusters_.TryPushBack(cluster)) {
                return ErrorCode::OutOfMemory;
            }
        }

        if (!sections_.TryPushBack(static_cast<uint32>(clusters_.Size()))) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

} // namespace rocks::ignis
