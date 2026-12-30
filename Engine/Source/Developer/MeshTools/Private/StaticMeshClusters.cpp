#include <MeshTools/StaticMeshClusters.h>

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshCluster.h>

namespace rocks {

namespace {

constexpr usize ClusterTriangleIndices = 3;

// 고르기(quick select)가 이만큼 나눠도 끝나지 않으면 구간을 정렬해 끝낸다(최악 입력 방지).
constexpr uint32 ClusterSelectMaxSteps = 64;

// 삼각형 하나의 중심(꼭짓점 합 — 나누지 않아도 순서가 같다)과 섹션 안 원래 순번이다.
struct ClusterTriangle {
    float center[3] = {};
    uint32 ordinal = 0;
};

void SwapTriangles(ClusterTriangle& left, ClusterTriangle& right) noexcept {
    const ClusterTriangle moved = left;
    left = right;
    right = moved;
}

// 아직 나눌 구간 [begin, end)이다.
struct ClusterRange {
    usize begin = 0;
    usize end = 0;
};

// axis 좌표 순이고 같으면 원래 순번이다(전체 순서 — 결과가 입력에만 달린다).
struct ClusterAxisLess {
    uint32 axis = 0;

    bool operator()(const ClusterTriangle& a, const ClusterTriangle& b) const noexcept {
        return a.center[axis] < b.center[axis] ||
               (a.center[axis] == b.center[axis] && a.ordinal < b.ordinal);
    }
};

// values를 앞 count개가 나머지보다 앞서도록 나눈다(앞뒤 안의 순서는 정하지 않는다).
void SelectClusterFront(Span<ClusterTriangle> values, usize count,
                        const ClusterAxisLess& less) noexcept {
    usize begin = 0;
    usize end = values.Size();
    for (uint32 step = 0; end - begin > 1; ++step) {
        if (step == ClusterSelectMaxSteps) {
            algo::Sort(values.Slice(begin, end - begin), less);
            return;
        }

        // 가운데 값(처음·가운데·끝 셋 중)을 기준으로 앞서는 것을 앞으로 모은다.
        const usize middle = begin + (end - begin) / 2;
        if (less(values[middle], values[begin])) {
            SwapTriangles(values[middle], values[begin]);
        }

        if (less(values[end - 1], values[begin])) {
            SwapTriangles(values[end - 1], values[begin]);
        }

        if (less(values[end - 1], values[middle])) {
            SwapTriangles(values[end - 1], values[middle]);
        }

        SwapTriangles(values[middle], values[end - 1]);
        const ClusterTriangle pivot = values[end - 1];
        usize split = begin;
        for (usize index = begin; index + 1 < end; ++index) {
            if (less(values[index], pivot)) {
                if (index != split) {
                    SwapTriangles(values[index], values[split]);
                }

                ++split;
            }
        }

        SwapTriangles(values[split], values[end - 1]);
        // values[split]은 제자리다. 앞이 count개가 되는 쪽만 더 나눈다.
        if (split == count || split + 1 == count) {
            return;
        }

        if (split < count) {
            begin = split + 1;
        } else {
            end = split;
        }
    }
}

// 구간의 중심이 가장 넓게 퍼진 축이다(같으면 앞 축).
uint32 LongestClusterAxis(Span<const ClusterTriangle> values) noexcept {
    float low[3] = {values[0].center[0], values[0].center[1], values[0].center[2]};
    float high[3] = {low[0], low[1], low[2]};
    for (const ClusterTriangle& value : values) {
        for (uint32 axis = 0; axis < 3; ++axis) {
            low[axis] = math::Min(low[axis], value.center[axis]);
            high[axis] = math::Max(high[axis], value.center[axis]);
        }
    }

    uint32 longest = 0;
    for (uint32 axis = 1; axis < 3; ++axis) {
        if (high[axis] - low[axis] > high[longest] - low[longest]) {
            longest = axis;
        }
    }

    return longest;
}

// 삼각형 목록을 묶음 크기의 배수 자리에서 되풀이해 나눈다.
Result<void> OrderClusterTriangles(Span<ClusterTriangle> triangles,
                                   Array<ClusterRange>& pending) noexcept {
    pending.Clear();
    if (auto pushed = pending.TryPushBack(ClusterRange{0, triangles.Size()}); !pushed) {
        return pushed;
    }

    while (!pending.IsEmpty()) {
        const ClusterRange range = pending.TryPopBack().Value();
        Span<ClusterTriangle> values = triangles.Slice(range.begin, range.end - range.begin);
        if (values.Size() <= MeshClusterTriangles) {
            algo::Sort(values, [](const ClusterTriangle& a, const ClusterTriangle& b) noexcept {
                return a.ordinal < b.ordinal;
            });
            continue;
        }

        const usize clusters = (values.Size() + MeshClusterTriangles - 1) / MeshClusterTriangles;
        const usize front = (clusters + 1) / 2 * MeshClusterTriangles;
        const ClusterAxisLess less{LongestClusterAxis(values)};
        SelectClusterFront(values, front, less);
        if (auto reserved = pending.TryEnsureCapacity(pending.Size() + 2); !reserved) {
            return reserved;
        }

        (void)pending.TryPushBack(ClusterRange{range.begin, range.begin + front});
        (void)pending.TryPushBack(ClusterRange{range.begin + front, range.end});
    }

    return Result<void>::Success();
}

} // namespace

Result<void> OrderStaticMeshClusters(StaticMeshBuildResult& built, Allocator& scratch) noexcept {
    Array<ClusterTriangle> triangles(scratch);
    Array<ClusterRange> pending(scratch);
    Array<uint32> source(scratch);
    for (const MeshBuildSection& section : built.sections) {
        if (section.triangleCount <= MeshClusterTriangles) {
            continue;
        }

        const usize indexCount = usize{section.triangleCount} * ClusterTriangleIndices;
        Span<uint32> indices = built.indices.View().Slice(section.firstIndex, indexCount);
        source.Clear();
        if (auto copied = source.TryAppend(Span<const uint32>(indices.Data(), indices.Size()));
            !copied) {
            return copied;
        }

        if (auto sized = triangles.TryResize(section.triangleCount); !sized) {
            return sized;
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const uint32* corner = source.Data() + usize{triangle} * ClusterTriangleIndices;
            const Vec3& a = built.positions[corner[0]];
            const Vec3& b = built.positions[corner[1]];
            const Vec3& c = built.positions[corner[2]];
            triangles[triangle] =
                ClusterTriangle{{a.x + b.x + c.x, a.y + b.y + c.y, a.z + b.z + c.z}, triangle};
        }

        if (auto ordered = OrderClusterTriangles(triangles.View(), pending); !ordered) {
            return ordered;
        }

        for (usize triangle = 0; triangle < triangles.Size(); ++triangle) {
            const usize from = usize{triangles[triangle].ordinal} * ClusterTriangleIndices;
            for (usize corner = 0; corner < ClusterTriangleIndices; ++corner) {
                indices[triangle * ClusterTriangleIndices + corner] = source[from + corner];
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
