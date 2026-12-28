#pragma once

#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 삼각형의 코너 하나다. 번호는 triangle * 3 + corner다.
struct TriangleCorner {
    uint32 triangle = 0;
    uint32 corner = 0;

    static TriangleCorner FromIndex(usize index) noexcept {
        return {static_cast<uint32>(index / 3), static_cast<uint32>(index % 3)};
    }

    usize Index() const noexcept {
        return usize{triangle} * 3 + corner;
    }
};

// 정점마다 값이 같은 코너끼리 묶는다. 묶음의 번호는 정점 번호의 차례이고, 같은 메시에서는 언제나
// 같다.
class CornerGroups {
public:
    explicit CornerGroups(Allocator& allocator) noexcept
        : groups_(allocator), heads_(allocator), ring_(allocator) {
    }

    // compare(TriangleCorner, TriangleCorner)는 한 정점의 두 코너를 견주어 음수, 0, 양수를 준다.
    // 0이면 같은 묶음이다. 오류: 묶음이 32비트 번호를 넘으면 CapacityExceeded, 그 밖은 allocator
    // 오류다.
    template <typename Compare>
    Result<void> Build(const DynamicMesh& mesh, const Compare& compare) noexcept {
        heads_.Clear();
        if (auto resized = groups_.TryResize(usize{mesh.TriangleIdLimit()} * 3); !resized) {
            return resized;
        }

        for (uint32& group : groups_) {
            group = InvalidMeshId;
        }

        for (const uint32 vertex : mesh.Vertices()) {
            if (auto grouped = GroupVertex(mesh, vertex, compare); !grouped) {
                return grouped;
            }
        }

        return Result<void>::Success();
    }

    // 코너 번호로 찾는 묶음 번호다. 없는 삼각형은 InvalidMeshId다.
    Span<const uint32> Groups() const noexcept {
        return groups_.View();
    }

    uint32 Count() const noexcept {
        return static_cast<uint32>(heads_.Size());
    }

    // 묶음을 대표하는 코너다. 번호가 가장 작은 코너다.
    TriangleCorner Head(uint32 group) const noexcept {
        return TriangleCorner::FromIndex(heads_[group]);
    }

private:
    template <typename Compare>
    Result<void> GroupVertex(const DynamicMesh& mesh, uint32 vertex,
                             const Compare& compare) noexcept {
        ring_.Clear();
        for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
            const uint32 corner = mesh.TriangleVertices(triangle).IndexOf(vertex);
            if (auto added = ring_.TryPushBack(usize{triangle} * 3 + corner); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        const auto order = [&compare](usize left, usize right) noexcept {
            const int32 difference =
                compare(TriangleCorner::FromIndex(left), TriangleCorner::FromIndex(right));
            return difference != 0 ? difference < 0 : left < right;
        };
        algo::Sort(ring_.View(), order);
        for (usize position = 0; position < ring_.Size(); ++position) {
            if (position == 0 || compare(TriangleCorner::FromIndex(ring_[position - 1]),
                                         TriangleCorner::FromIndex(ring_[position])) != 0) {
                if (heads_.Size() >= InvalidMeshId) {
                    return Result<void>::Failure(ErrorCode::CapacityExceeded);
                }

                if (auto added = heads_.TryPushBack(ring_[position]); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            groups_[ring_[position]] = Count() - 1;
        }

        return Result<void>::Success();
    }

    Array<uint32> groups_;
    Array<usize> heads_;
    // 정점 하나의 코너다. 정점마다 다시 쓴다.
    Array<usize> ring_;
};

} // namespace rocks::detail
