#include "MeshSurfaceTree.h"
#include "SkinVoxels.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/DynamicMesh.h>
#include <MeshOperations/MeshOperationStop.h>

namespace rocks {

namespace skin_voxels_file {

// 이만큼 셀 때마다 그만둘지 묻는다.
constexpr usize StopInterval = 4096;
// 닿기만 한 칸도 지나는 칸이다.
constexpr double TouchTolerance = 1.0e-9;
constexpr double IsInsideWinding = 0.5;
constexpr double EdgeCells = 2.25;

// 가운데가 0이고 반 길이가 half인 정육면체와 삼각형이 만나는가다(분리 축).
bool TouchesCube(const Vec3d (&corners)[3], double half) noexcept {
    const auto separates = [&](const Vec3d& axis) noexcept {
        const double first = Dot(corners[0], axis);
        const double second = Dot(corners[1], axis);
        const double third = Dot(corners[2], axis);
        const double reach = half * (math::Abs(axis.x) + math::Abs(axis.y) + math::Abs(axis.z)) *
                             (1.0 + TouchTolerance);
        return math::Min(first, math::Min(second, third)) > reach ||
               math::Max(first, math::Max(second, third)) < -reach;
    };
    const Vec3d units[3] = {{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    const Vec3d edges[3] = {corners[1] - corners[0], corners[2] - corners[1],
                            corners[0] - corners[2]};
    for (const Vec3d& unit : units) {
        if (separates(unit)) {
            return false;
        }

        for (const Vec3d& edge : edges) {
            if (separates(Cross(unit, edge))) {
                return false;
            }
        }
    }

    return !separates(Cross(edges[0], edges[1]));
}

// start + delta * t가 [low, high]인 t로 [first, last]를 줄인다. 비면 거짓이다.
bool ClipToSlab(double start, double delta, double low, double high, double& first,
                double& last) noexcept {
    if (delta == 0.0) {
        return start >= low && start <= high;
    }

    const double one = (low - start) / delta;
    const double other = (high - start) / delta;
    first = math::Max(first, math::Min(one, other));
    last = math::Min(last, math::Max(one, other));
    return first <= last;
}

// 이웃 26칸을 차례로 준다.
template <class Visit>
void VisitNeighbors(const Visit& visit) noexcept {
    for (int32 z = -1; z <= 1; ++z) {
        for (int32 y = -1; y <= 1; ++y) {
            for (int32 x = -1; x <= 1; ++x) {
                if (x != 0 || y != 0 || z != 0) {
                    visit(x, y, z);
                }
            }
        }
    }
}

} // namespace skin_voxels_file

using namespace skin_voxels_file;

SkinVoxels::Cell SkinVoxels::CellAt(usize index) const noexcept {
    const usize row = index / static_cast<usize>(counts_.x);
    return {static_cast<int32>(index % static_cast<usize>(counts_.x)),
            static_cast<int32>(row % static_cast<usize>(counts_.y)),
            static_cast<int32>(row / static_cast<usize>(counts_.y))};
}

SkinVoxels::Cell SkinVoxels::CellOf(const Vec3d& point) const noexcept {
    // 멀리 있는 본도 int32에 들게 먼저 자른다. 격자 밖은 밖으로 남는다.
    const auto along = [this](double value, double origin, int32 count) noexcept {
        return static_cast<int32>(
            math::Clamp(math::Floor((value - origin) / size_), -1.0, static_cast<double>(count)));
    };
    return {along(point.x, origin_.x, counts_.x), along(point.y, origin_.y, counts_.y),
            along(point.z, origin_.z, counts_.z)};
}

Vec3d SkinVoxels::CenterOf(const Cell& cell) const noexcept {
    return origin_ + Vec3d(static_cast<double>(cell.x) + 0.5, static_cast<double>(cell.y) + 0.5,
                           static_cast<double>(cell.z) + 0.5) *
                         size_;
}

bool SkinVoxels::Contains(const Cell& cell) const noexcept {
    return cell.x >= 0 && cell.y >= 0 && cell.z >= 0 && cell.x < counts_.x && cell.y < counts_.y &&
           cell.z < counts_.z;
}

bool SkinVoxels::IsEdge(const Cell& cell) const noexcept {
    return cell.x == 0 || cell.y == 0 || cell.z == 0 || cell.x == counts_.x - 1 ||
           cell.y == counts_.y - 1 || cell.z == counts_.z - 1;
}

Result<void> SkinVoxels::Build(const DynamicMesh& mesh, Span<const Vec3d> positions,
                               uint32 resolution, const MeshOperationStop& stop) noexcept {
    states_.Clear();
    slots_.Clear();
    cells_.Clear();
    constexpr double Largest = NumericLimits<double>::Max();
    Vec3d low(Largest, Largest, Largest);
    Vec3d high(-Largest, -Largest, -Largest);
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d& position = positions[vertex];
        low = Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                    math::Min(low.z, position.z));
        high = Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                     math::Max(high.z, position.z));
    }

    const Vec3d extent = high - low;
    size_ = math::Max(extent.x, math::Max(extent.y, extent.z)) / static_cast<double>(resolution);
    // 메시 둘레에 빈 칸을 두 겹 둔다. 가장자리와 그 안쪽 한 겹은 메시 상자의 밖이라 늘 밖이다.
    // 반올림으로 밀려도 그렇게 0.25칸을 더한다.
    origin_ = low - Vec3d(size_, size_, size_) * EdgeCells;
    const auto count = [this](double length) noexcept {
        return static_cast<int32>(math::Floor(length / size_ + EdgeCells)) + 4;
    };
    counts_ = {count(extent.x), count(extent.y), count(extent.z)};
    const usize cells = static_cast<usize>(counts_.x) * static_cast<usize>(counts_.y) *
                        static_cast<usize>(counts_.z);
    if (cells > MaxCells) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    MeshSurfaceTree tree(states_.GetAllocator());
    if (auto built = tree.Build(mesh, positions); !built) {
        return built;
    }

    if (auto prepared = tree.PrepareWinding(); !prepared) {
        return prepared;
    }

    if (auto sized = states_.TryResize(cells); !sized) {
        return sized;
    }

    if (auto marked = MarkSurface(mesh, positions, stop); !marked || stop.IsRequested()) {
        return marked;
    }

    if (auto found = FindSides(tree, stop); !found || stop.IsRequested()) {
        return found;
    }

    return NumberCells();
}

// 삼각형이 지나는 칸과 정점이 든 칸을 표시하고 cells_에 모은다.
Result<void> SkinVoxels::MarkSurface(const DynamicMesh& mesh, Span<const Vec3d> positions,
                                     const MeshOperationStop& stop) noexcept {
    const auto mark = [this](const Cell& cell) noexcept {
        State& state = states_[IndexOf(cell)];
        if (state == State::Surface) {
            return Result<void>::Success();
        }

        state = State::Surface;
        return cells_.TryPushBack(static_cast<uint32>(IndexOf(cell)));
    };

    for (const uint32 vertex : mesh.Vertices()) {
        if (auto marked = mark(CellOf(positions[vertex])); !marked) {
            return marked;
        }
    }

    for (const uint32 triangle : mesh.Triangles()) {
        const MeshIndexTriple ids = mesh.TriangleVertices(triangle);
        const Vec3d corners[3] = {positions[ids[0]], positions[ids[1]], positions[ids[2]]};
        Cell low = CellOf(corners[0]);
        Cell high = low;
        for (const Vec3d& corner : corners) {
            const Cell cell = CellOf(corner);
            low = {math::Min(low.x, cell.x), math::Min(low.y, cell.y), math::Min(low.z, cell.z)};
            high = {math::Max(high.x, cell.x), math::Max(high.y, cell.y),
                    math::Max(high.z, cell.z)};
        }

        for (int32 z = low.z; z <= high.z; ++z) {
            // 삼각형이 작아도 칸 한 겹마다 묻는다: 묻는 값이 싸다.
            if (stop.IsRequested()) {
                return Result<void>::Success();
            }

            for (int32 y = low.y; y <= high.y; ++y) {
                for (int32 x = low.x; x <= high.x; ++x) {
                    const Cell cell{x, y, z};
                    if (states_[IndexOf(cell)] == State::Surface) {
                        continue;
                    }

                    const Vec3d center = CenterOf(cell);
                    const Vec3d local[3] = {corners[0] - center, corners[1] - center,
                                            corners[2] - center};
                    if (!TouchesCube(local, size_ * 0.5)) {
                        continue;
                    }

                    if (auto marked = mark(cell); !marked) {
                        return marked;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

// 겉면의 이웃에서 시작해, 안팎이 바뀌는 자리를 따라서만 winding number를 센다. 바뀌는 자리는 모두
// 센 칸으로 둘러싸이므로 세지 않은 칸은 같은 줄의 앞 칸과 같은 쪽이다.
Result<void> SkinVoxels::FindSides(const MeshSurfaceTree& tree,
                                   const MeshOperationStop& stop) noexcept {
    Array<uint32> front(states_.GetAllocator());
    const auto enter = [&](usize index, bool inside) noexcept {
        states_[index] = inside ? State::InsideFront : State::OutsideFront;
        return front.TryPushBack(static_cast<uint32>(index));
    };

    Result<void> done = Result<void>::Success();
    for (usize index = 0; index < cells_.Size() && done; ++index) {
        if (index % StopInterval == 0 && stop.IsRequested()) {
            return done;
        }

        const Cell cell = CellAt(cells_[index]);
        VisitNeighbors([&](int32 x, int32 y, int32 z) noexcept {
            const Cell next{cell.x + x, cell.y + y, cell.z + z};
            const usize at = IndexOf(next);
            if (done && states_[at] == State::Unknown) {
                done = enter(at, IsInsideMesh(tree, next));
            }
        });
    }

    for (usize index = 0; index < front.Size() && done; ++index) {
        if (index % StopInterval == 0 && stop.IsRequested()) {
            return done;
        }

        const Cell cell = CellAt(front[index]);
        const bool inside = IsInside(states_[front[index]]);
        VisitNeighbors([&](int32 x, int32 y, int32 z) noexcept {
            const Cell next{cell.x + x, cell.y + y, cell.z + z};
            if (!done || !Contains(next)) {
                return;
            }

            const usize at = IndexOf(next);
            State& state = states_[at];
            if (state == State::Unknown) {
                state = IsInsideMesh(tree, next) ? State::Inside : State::Outside;
            }

            if ((state == State::Inside || state == State::Outside) && IsInside(state) != inside) {
                done = enter(at, IsInside(state));
            }
        });
    }

    return done;
}

bool SkinVoxels::IsInsideMesh(const MeshSurfaceTree& tree, const Cell& cell) const noexcept {
    return !IsEdge(cell) && tree.Winding(CenterOf(cell)) >= IsInsideWinding;
}

Result<void> SkinVoxels::NumberCells() noexcept {
    if (auto sized = slots_.TryResize(states_.Size()); !sized) {
        return sized;
    }

    cells_.Clear();
    const usize row = static_cast<usize>(counts_.x);
    bool inside = false;
    for (usize index = 0; index < states_.Size(); ++index) {
        // 줄의 첫 칸은 늘 밖이다. 끝 칸에 이르기 전에 밖으로 돌아온다.
        const State state = states_[index];
        inside = index % row != 0 && (state == State::Unknown ? inside : IsInside(state));

        slots_[index] = NoSlot;
        if (state != State::Surface && !inside) {
            continue;
        }

        slots_[index] = static_cast<uint32>(cells_.Size());
        if (auto pushed = cells_.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }
    }

    states_.Clear();
    if (auto sized = queue_.TryResize(cells_.Size()); !sized) {
        return sized;
    }

    if (auto sized = waits_.TryResize(cells_.Size()); !sized) {
        return sized;
    }

    for (uint8& waits : waits_) {
        waits = 0;
    }

    return Result<void>::Success();
}

uint32 SkinVoxels::SlotOf(const Vec3d& point) const noexcept {
    const Cell cell = CellOf(point);
    return Contains(cell) ? slots_[IndexOf(cell)] : NoSlot;
}

void SkinVoxels::Reach(uint32 slot, float distance, Span<float> distances) noexcept {
    if (slot == NoSlot || distances[slot] <= distance) {
        return;
    }

    distances[slot] = distance;
    if (waits_[slot] == 0) {
        waits_[slot] = 1;
        queue_[(queueFirst_ + queueCount_++) % queue_.Size()] = slot;
    }
}

// 선분이 지나는 칸 하나다. 밖의 칸이면 안쪽 이웃이 한 걸음 거리다.
void SkinVoxels::Seed(const Cell& cell, Span<float> distances) noexcept {
    const uint32 slot = slots_[IndexOf(cell)];
    if (slot != NoSlot) {
        Reach(slot, 0.0f, distances);
        return;
    }

    VisitNeighbors([&](int32 x, int32 y, int32 z) noexcept {
        const Cell next{cell.x + x, cell.y + y, cell.z + z};
        if (Contains(next)) {
            const double step = math::Sqrt(static_cast<double>(x * x + y * y + z * z)) * size_;
            Reach(slots_[IndexOf(next)], static_cast<float>(step), distances);
        }
    });
}

void SkinVoxels::Spread(const Vec3d& start, Span<const Vec3d> ends, float farthest,
                        Span<float> distances, const MeshOperationStop& stop) noexcept {
    for (float& distance : distances) {
        distance = farthest;
    }

    const auto slabLow = [this](double origin, int32 cell) noexcept {
        return origin + static_cast<double>(cell) * size_;
    };
    for (const Vec3d& end : ends) {
        const Vec3d delta = end - start;
        const Cell first = CellOf(start);
        const Cell last = CellOf(end);
        for (int32 z = math::Max(0, math::Min(first.z, last.z));
             z <= math::Min(counts_.z - 1, math::Max(first.z, last.z)); ++z) {
            double inZ = 0.0;
            double outZ = 1.0;
            const double lowZ = slabLow(origin_.z, z);
            if (!ClipToSlab(start.z, delta.z, lowZ, lowZ + size_, inZ, outZ)) {
                continue;
            }

            for (int32 y = math::Max(0, math::Min(first.y, last.y));
                 y <= math::Min(counts_.y - 1, math::Max(first.y, last.y)); ++y) {
                double in = inZ;
                double out = outZ;
                const double lowY = slabLow(origin_.y, y);
                if (!ClipToSlab(start.y, delta.y, lowY, lowY + size_, in, out)) {
                    continue;
                }

                // 이 줄에서 선분이 지나는 칸은 이어져 있다.
                const int32 one = CellOf(start + delta * in).x;
                const int32 other = CellOf(start + delta * out).x;
                for (int32 x = math::Max(0, math::Min(one, other));
                     x <= math::Min(counts_.x - 1, math::Max(one, other)); ++x) {
                    Seed({x, y, z}, distances);
                }
            }
        }
    }

    // 걸음의 길이는 면, 모서리, 꼭짓점을 맞댄 이웃의 셋이다.
    const float steps[3] = {static_cast<float>(size_), static_cast<float>(size_ * math::Sqrt(2.0)),
                            static_cast<float>(size_ * math::Sqrt(3.0))};
    usize seen = 0;
    bool stopped = false;
    while (queueCount_ > 0) {
        const uint32 slot = queue_[queueFirst_];
        queueFirst_ = (queueFirst_ + 1) % queue_.Size();
        --queueCount_;
        waits_[slot] = 0;
        stopped = stopped || (seen++ % StopInterval == 0 && stop.IsRequested());
        if (stopped) {
            // 다음에 쓸 수 있게 줄을 비운다.
            continue;
        }

        // 번호가 있는 칸은 가장자리에 없으므로 이웃이 모두 격자 안이다.
        const Cell cell = CellAt(cells_[slot]);
        const float distance = distances[slot];
        VisitNeighbors([&](int32 x, int32 y, int32 z) noexcept {
            const uint32 next = slots_[IndexOf({cell.x + x, cell.y + y, cell.z + z})];
            Reach(next, distance + steps[x * x + y * y + z * z - 1], distances);
        });
    }
}

} // namespace rocks
