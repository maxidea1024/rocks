#include "MeshBiharmonicSolver.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshOperationStop.h>

namespace rocks {

namespace {

// 이보다 작은 묶음은 더 나누지 않는다.
constexpr uint32 SmallestPart = 48;
// 이만큼의 열마다 그만둘지 묻는다.
constexpr uint32 ColumnsPerStopCheck = 64;

// 아직 나누지 않은 order_의 한 토막이다.
struct Part {
    uint32 first = 0;
    uint32 end = 0;
};

// 반씩 나누므로 기다리는 토막은 깊이보다 하나 많을 뿐이다.
constexpr uint32 MaxWaitingParts = 40;

} // namespace

MeshBiharmonicSolver::MeshBiharmonicSolver(Allocator& allocator) noexcept
    : laplacian_(allocator), order_(allocator), placeOf_(allocator), marks_(allocator),
      parents_(allocator), starts_(allocator), rows_(allocator), lower_(allocator),
      pivots_(allocator), filled_(allocator), path_(allocator), flags_(allocator), sums_(allocator),
      ordered_(allocator) {
}

// LᵀL에서 row와 이어진 칸을 찾는다. 같은 칸이 여러 번 나올 수 있다. 이웃은 서로 이웃이므로 row를
// 담은 줄은 row의 이웃의 줄이다.
template <typename Visit>
void MeshBiharmonicSolver::VisitCoupled(uint32 row, const Visit& visit) const noexcept {
    const uint32 vertex = laplacian_.VertexOf(row);
    for (const uint32 neighbor : laplacian_.Columns(row)) {
        const uint32 through = laplacian_.RowOf(neighbor);
        if (through == InvalidMeshId) {
            continue;
        }

        const Span<const uint32> columns = laplacian_.Columns(through);
        const Span<const double> values = laplacian_.Values(through);
        double own = 0.0;
        for (usize index = 0; index < columns.Size(); ++index) {
            if (columns[index] == vertex) {
                own = values[index];
                break;
            }
        }

        for (usize index = 0; index < columns.Size(); ++index) {
            if (const uint32 other = laplacian_.RowOf(columns[index]); other != InvalidMeshId) {
                visit(other, own * values[index]);
            }
        }
    }
}

Result<void> MeshBiharmonicSolver::Prepare(const DynamicMesh& mesh,
                                           MeshLaplacianWeights weights) noexcept {
    if (auto built = laplacian_.Build(mesh, weights); !built) {
        return built;
    }

    const uint32 count = laplacian_.RowCount();
    for (Array<uint32>* values :
         {&order_, &placeOf_, &marks_, &parents_, &filled_, &path_, &flags_}) {
        values->Clear();
        if (auto sized = values->TryResize(count); !sized) {
            return sized;
        }
    }

    for (Array<double>* values : {&pivots_, &sums_}) {
        values->Clear();
        if (auto sized = values->TryResize(count); !sized) {
            return sized;
        }
    }

    if (auto sized = ordered_.TryResize(count); !sized) {
        return sized;
    }

    Order(mesh);
    return CountFill();
}

// 토막을 긴 축의 가운데로 나누고, 뒤쪽에서 앞쪽과 이어진 것을 떼어 맨 뒤에 둔다. 앞쪽과 남은 뒤쪽은
// 서로 이어지지 않으므로 한쪽을 나누는 동안 다른 쪽에 칸이 채워지지 않는다.
void MeshBiharmonicSolver::Order(const DynamicMesh& mesh) noexcept {
    const uint32 count = laplacian_.RowCount();
    for (uint32 row = 0; row < count; ++row) {
        order_[row] = row;
    }

    const auto positionOf = [&](uint32 row) noexcept {
        return mesh.Position(laplacian_.VertexOf(row));
    };
    Part waiting[MaxWaitingParts];
    uint32 waitingCount = 1;
    waiting[0] = {0, count};
    uint32 mark = 0;
    while (waitingCount > 0) {
        const Part part = waiting[--waitingCount];
        if (part.end - part.first <= SmallestPart) {
            continue;
        }

        const Span<uint32> rows = order_.View().Slice(part.first, part.end - part.first);
        Vec3d low = positionOf(rows[0]);
        Vec3d high = low;
        for (const uint32 row : rows) {
            const Vec3d position = positionOf(row);
            low = Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                        math::Min(low.z, position.z));
            high = Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                         math::Max(high.z, position.z));
        }

        const Vec3d size = high - low;
        const auto along = [&](uint32 row) noexcept {
            const Vec3d position = positionOf(row);
            return size.x >= size.y && size.x >= size.z ? position.x
                   : size.y >= size.z                   ? position.y
                                                        : position.z;
        };
        algo::Sort(rows, [&](uint32 left, uint32 right) noexcept {
            const double leftAlong = along(left);
            const double rightAlong = along(right);
            return leftAlong != rightAlong ? leftAlong < rightAlong : left < right;
        });

        const uint32 half = (part.end - part.first) / 2;
        ++mark;
        for (uint32 index = 0; index < half; ++index) {
            marks_[rows[index]] = mark;
        }

        uint32 end = part.end - part.first;
        for (uint32 index = half; index < end;) {
            bool touches = false;
            VisitCoupled(rows[index],
                         [&](uint32 other, double) noexcept { touches |= marks_[other] == mark; });
            if (!touches) {
                ++index;
                continue;
            }

            --end;
            const uint32 moved = rows[index];
            rows[index] = rows[end];
            rows[end] = moved;
        }

        waiting[waitingCount++] = {part.first, part.first + half};
        waiting[waitingCount++] = {part.first + half, part.first + end};
    }

    for (uint32 place = 0; place < count; ++place) {
        placeOf_[order_[place]] = place;
    }
}

// 나눌 때의 나무와 열마다 채워질 칸의 수를 센다(Davis, "Algorithm 849: A Concise Sparse Cholesky
// Factorization Package"의 기호 단계).
Result<void> MeshBiharmonicSolver::CountFill() noexcept {
    const uint32 count = laplacian_.RowCount();
    for (uint32 place = 0; place < count; ++place) {
        parents_[place] = InvalidMeshId;
        flags_[place] = place;
        filled_[place] = 0;
        VisitCoupled(order_[place], [&](uint32 other, double) noexcept {
            for (uint32 at = placeOf_[other]; at < place && flags_[at] != place;
                 at = parents_[at]) {
                if (parents_[at] == InvalidMeshId) {
                    parents_[at] = place;
                }

                ++filled_[at];
                flags_[at] = place;
            }
        });
    }

    starts_.Clear();
    if (auto sized = starts_.TryResize(count + 1); !sized) {
        return sized;
    }

    uint64 total = 0;
    for (uint32 place = 0; place < count; ++place) {
        total += filled_[place];
        if (total > NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        starts_[place + 1] = static_cast<uint32>(total);
    }

    rows_.Clear();
    lower_.Clear();
    if (auto sized = rows_.TryResize(static_cast<usize>(total)); !sized) {
        return sized;
    }

    return lower_.TryResize(static_cast<usize>(total));
}

// 한 줄씩 나눈다(같은 글의 수치 단계).
Result<bool> MeshBiharmonicSolver::Factor(Span<const double> weights,
                                          const MeshOperationStop& stop) noexcept {
    const uint32 count = laplacian_.RowCount();
    for (uint32 place = 0; place < count; ++place) {
        filled_[place] = 0;
        flags_[place] = InvalidMeshId;
        sums_[place] = 0.0;
    }

    for (uint32 place = 0; place < count; ++place) {
        if (place % ColumnsPerStopCheck == 0 && stop.IsRequested()) {
            return Result<bool>::Success(false);
        }

        // 이 줄에 값이 생길 열을 나무의 차례로 모은다.
        uint32 top = count;
        flags_[place] = place;
        VisitCoupled(order_[place], [&](uint32 other, double value) noexcept {
            uint32 at = placeOf_[other];
            if (at > place) {
                return;
            }

            sums_[at] += value;
            uint32 length = 0;
            for (; flags_[at] != place; at = parents_[at]) {
                path_[length++] = at;
                flags_[at] = place;
            }

            while (length > 0) {
                path_[--top] = path_[--length];
            }
        });

        double pivot = sums_[place] + weights[order_[place]];
        sums_[place] = 0.0;
        for (; top < count; ++top) {
            const uint32 column = path_[top];
            const double value = sums_[column];
            sums_[column] = 0.0;
            const uint32 first = starts_[column];
            const uint32 end = first + filled_[column];
            for (uint32 index = first; index < end; ++index) {
                sums_[rows_[index]] -= lower_[index] * value;
            }

            const double scaled = value / pivots_[column];
            pivot -= scaled * value;
            rows_[end] = place;
            lower_[end] = scaled;
            ++filled_[column];
        }

        if (!(pivot > 0.0) || !math::IsFinite(pivot)) {
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        pivots_[place] = pivot;
    }

    return Result<bool>::Success(true);
}

void MeshBiharmonicSolver::Bend(Span<const Vec3d> positions, Span<Vec3d> forces) const noexcept {
    for (uint32 row = 0; row < laplacian_.RowCount(); ++row) {
        const Vec3d bend = laplacian_.Apply(row, positions);
        const Span<const uint32> columns = laplacian_.Columns(row);
        const Span<const double> values = laplacian_.Values(row);
        for (usize index = 0; index < columns.Size(); ++index) {
            if (const uint32 other = laplacian_.RowOf(columns[index]); other != InvalidMeshId) {
                forces[other] -= bend * values[index];
            }
        }
    }
}

void MeshBiharmonicSolver::Solve(Span<Vec3d> forces) noexcept {
    const uint32 count = laplacian_.RowCount();
    for (uint32 place = 0; place < count; ++place) {
        ordered_[place] = forces[order_[place]];
    }

    for (uint32 place = 0; place < count; ++place) {
        const Vec3d value = ordered_[place];
        for (uint32 index = starts_[place]; index < starts_[place + 1]; ++index) {
            ordered_[rows_[index]] -= value * lower_[index];
        }
    }

    for (uint32 place = count; place-- > 0;) {
        Vec3d value = ordered_[place] * (1.0 / pivots_[place]);
        for (uint32 index = starts_[place]; index < starts_[place + 1]; ++index) {
            value -= ordered_[rows_[index]] * lower_[index];
        }

        ordered_[place] = value;
    }

    for (uint32 place = 0; place < count; ++place) {
        forces[order_[place]] = ordered_[place];
    }
}

} // namespace rocks
