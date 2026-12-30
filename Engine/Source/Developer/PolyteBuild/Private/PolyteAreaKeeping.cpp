#include "PolyteAreaKeeping.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <MeshReduction/MeshSimplify.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <RenderBase/LcgFractionStream.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_area_keeping {

// 잃은 넓이가 남은 넓이의 이 배를 넘으면 밀지 않는다(UE — 잎 몇 장이 갑자기 거대해지는 것보다
// 넓이를 조금 잃는 편이 낫다).
constexpr double MaxAreaRatio = 4.0;
// 두 변이 거의 반대쪽을 보는 정점은 밀지 않는다(UE).
constexpr float MinNormalLengthSquared = 0.1f;
constexpr float MinEdgeWeight = 1.0e-6f;
// 정점마다 미는 거리를 0.75–1.25배로 흩는다(UE).
constexpr float ScaleSpread = 0.5f;
constexpr float ScaleLow = 0.75f;

constexpr uint32 OwnerBits = 32;

uint64 EdgeKey(uint32 from, uint32 to) noexcept {
    return static_cast<uint64>(from) << OwnerBits | to;
}

bool Contains(Span<const uint64> sorted, uint64 key) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (sorted[middle] < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < sorted.Size() && sorted[low] == key;
}

} // namespace polyte_area_keeping

} // namespace

void AddSectionAreas(const WorkMesh& work, Span<const Vec3> positions, Span<const uint32> indices,
                     Span<double> areas) noexcept {
    for (usize first = 0; first < indices.Size(); first += 3) {
        const uint32* const corners = &indices[first];
        areas[TriangleSection(work, corners)] += static_cast<double>(
            TriangleArea(positions[corners[0]], positions[corners[1]], positions[corners[2]]));
    }
}

Result<void> WidenOpenBorders(const WorkMesh& work, Span<const double> areasBefore,
                              Span<Vec3> positions, Span<const uint32> indices) noexcept {
    using namespace polyte_area_keeping;
    Allocator& allocator = work.positions.GetAllocator();
    Array<double> areas(allocator);
    if (auto filled = FillArray(areas, areasBefore.Size(), 0.0); !filled) {
        return filled;
    }

    AddSectionAreas(work, positions, indices, areas.View());
    uint32 section = 0;
    double lost = 0.0;
    for (usize index = 0; index < areas.Size(); ++index) {
        if (areasBefore[index] - areas[index] > lost) {
            lost = areasBefore[index] - areas[index];
            section = static_cast<uint32>(index);
        }
    }

    if (lost <= 0.0 || lost > MaxAreaRatio * areas[section]) {
        return Result<void>::Success();
    }

    Array<uint32> owners(allocator);
    Array<uint64> edges(allocator);
    Array<Vec4> pushes(allocator);
    if (!FillArray(owners, positions.Size(), uint32{0}) || !edges.TryReserve(indices.Size()) ||
        !pushes.TryResize(positions.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto found = FindSharedPositions(positions, owners.View()); !found) {
        return found;
    }

    for (usize first = 0; first < indices.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            (void)edges.TryPushBack(EdgeKey(owners[indices[first + corner]],
                                            owners[indices[first + (corner + 1) % 3]]));
        }
    }

    algo::Sort(edges.View());
    double perimeter = 0.0;
    uint32 edgeCount = 0;
    for (usize first = 0; first < indices.Size(); first += 3) {
        const uint32* const corners = &indices[first];
        if (TriangleSection(work, corners) != section) {
            continue;
        }

        const Vec3& origin = positions[corners[0]];
        const Vec3 face = Cross(positions[corners[2]] - origin, positions[corners[1]] - origin);
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 from = owners[corners[corner]];
            const uint32 to = owners[corners[(corner + 1) % 3]];
            if (Contains(edges.View(), EdgeKey(to, from))) {
                continue;
            }

            const Vec3 edge = positions[to] - positions[from];
            const Vec3 outward = Cross(face, edge);
            const float length = edge.Length();
            const float outwardLength = outward.Length();
            ++edgeCount;
            perimeter += static_cast<double>(length);
            if (!(outwardLength > 0.0f)) {
                continue;
            }

            const Vec3 push = outward * (length / outwardLength);
            const uint32 ends[] = {from, to};
            for (const uint32 vertex : ends) {
                Vec4& sum = pushes[vertex];
                sum = Vec4(sum.x + push.x, sum.y + push.y, sum.z + push.z, sum.w + length);
            }
        }
    }

    if (!(perimeter > 0.0)) {
        return Result<void>::Success();
    }

    // 같은 위치의 정점은 함께 옮겨야 틈이 없으므로 미는 거리를 위치마다 한 번 정한다. 잠긴 정점과
    // 위치가 같으면 잠근다.
    const auto distance = static_cast<float>(lost / perimeter);
    render::LcgFractionStream random(edgeCount);
    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        if ((work.flags[vertex] & MeshSimplifyVertexLocked) != 0) {
            pushes[owners[vertex]].w = 0.0f;
        }
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        if (owners[vertex] != vertex) {
            continue;
        }

        Vec4& sum = pushes[vertex];
        Vec3 move(0.0f, 0.0f, 0.0f);
        if (sum.w > MinEdgeWeight) {
            const float scale = random.NextFraction() * ScaleSpread + ScaleLow;
            const Vec3 normal = Vec3(sum.x, sum.y, sum.z) / sum.w;
            const float lengthSquared = normal.LengthSquared();
            if (lengthSquared > MinNormalLengthSquared) {
                move = normal * (scale * distance / lengthSquared);
            }
        }

        sum = Vec4(move.x, move.y, move.z, 0.0f);
    }

    for (usize vertex = 0; vertex < positions.Size(); ++vertex) {
        const Vec4& move = pushes[owners[vertex]];
        positions[vertex] += Vec3(move.x, move.y, move.z);
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
