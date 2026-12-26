// component를 더할 수 있는 칸(Docs/Design/Terrain 7.9.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/World/TerrainAddCandidates.h>

#include <Core/Algorithms.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainMissingHeights.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr usize CandidateCorners = TerrainAddCandidate::CornerCount;

// 삼각형 변에 걸친 점을 받는 여유다(무게중심 좌표). 두 삼각형이 나눠 쓰는 대각선에 틈이 없게 한다.
constexpr double CandidateEdgeTolerance = 1e-9;

// component 하나의 네 모서리 병합 높이다.
struct CandidateCornerHeights {
    uint16 values[CandidateCorners] = {};
};

// 이웃이 칸에 모서리 높이를 주는 짝이다(칸의 모서리, 그것과 겹치는 이웃의 모서리).
struct CandidateCornerPair {
    usize cell = 0;
    usize neighbor = 0;
};

constexpr usize CandidateMaxPairs = 2;

// 이웃 하나가 주는 짝들이다. 대각선은 하나, 변은 둘이다.
struct CandidateNeighbor {
    IntVec2 offset;
    CandidateCornerPair pairs[CandidateMaxPairs];
    usize pairCount = 0;
};

// 대각선이 먼저다(TerrainMissingHeights와 같은 순서).
constexpr CandidateNeighbor CandidateNeighbors[TerrainComponentKeys::NeighborCount] = {
    {IntVec2(-1, -1), {{0, 3}, {}}, 1},    {IntVec2(1, -1), {{1, 2}, {}}, 1},
    {IntVec2(-1, 1), {{2, 1}, {}}, 1},     {IntVec2(1, 1), {{3, 0}, {}}, 1},
    {IntVec2(-1, 0), {{0, 1}, {2, 3}}, 2}, {IntVec2(1, 0), {{1, 0}, {3, 2}}, 2},
    {IntVec2(0, -1), {{0, 2}, {1, 3}}, 2}, {IntVec2(0, 1), {{2, 0}, {3, 1}}, 2}};

// component의 네 모서리 병합 높이를 읽는다. 읽을 수 없으면(편집 소스 없음 등) 거짓이다.
bool CandidateReadCorners(World& world, ObjectHandle component, int32 componentSizeQuads,
                          CandidateCornerHeights& out) noexcept {
    const usize last = static_cast<usize>(componentSizeQuads);
    const usize verts = last + 1;
    auto read = world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
        const TerrainComponentEditData* data = value.EditData();
        if (data == nullptr || data->merged.heights.Size() != verts * verts) {
            return false;
        }

        const Array<uint16>& heights = data->merged.heights;
        out.values[0] = heights[0];
        out.values[1] = heights[last];
        out.values[2] = heights[last * verts];
        out.values[3] = heights[last * verts + last];
        return true;
    });
    return read && read.Value();
}

// 삼각형 (a, b, c)와 ray의 교차다(Möller–Trumbore, 양면). 맞으면 ray 매개변수를 out에 쓴다.
bool CandidateHitTriangle(const Vec3d& origin, const Vec3d& direction, const Vec3d& a,
                          const Vec3d& b, const Vec3d& c, double& out) noexcept {
    const Vec3d edge1 = b - a;
    const Vec3d edge2 = c - a;
    const Vec3d p = Cross(direction, edge2);
    const double determinant = Dot(edge1, p);
    if (determinant == 0.0) {
        return false;
    }

    const double inverse = 1.0 / determinant;
    const Vec3d toOrigin = origin - a;
    const double u = Dot(toOrigin, p) * inverse;
    if (!(u >= -CandidateEdgeTolerance && u <= 1.0 + CandidateEdgeTolerance)) {
        return false;
    }

    const Vec3d q = Cross(toOrigin, edge1);
    const double v = Dot(direction, q) * inverse;
    if (!(v >= -CandidateEdgeTolerance && u + v <= 1.0 + CandidateEdgeTolerance)) {
        return false;
    }

    const double distance = Dot(edge2, q) * inverse;
    if (!(distance >= 0.0)) {
        return false;
    }

    out = distance;
    return true;
}

} // namespace

Result<void> TerrainAddCandidates::Rebuild(World& world, const Guid& terrainGuid) noexcept {
    Clear();
    const auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const TerrainInfo* info = subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const int32 quads = info->ComponentSizeQuads();
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    HashMap<uint64, CandidateCornerHeights> heights(TerrainAllocator());
    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        CandidateCornerHeights corners;
        if (!key.HasValue() || !CandidateReadCorners(world, component, quads, corners)) {
            continue;
        }

        if (auto inserted = heights.Insert(TerrainComponentKeys::Pack(*key), corners); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    auto fail = [this](ErrorCode error) noexcept {
        Clear();
        return Result<void>::Failure(error);
    };

    for (const ObjectHandle component : components) {
        const Optional<IntVec2> key = info->ComponentKey(component);
        if (!key.HasValue()) {
            continue;
        }

        for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
            const IntVec2 cell = *key + offset;
            const uint64 packed = TerrainComponentKeys::Pack(cell);
            if (!info->FindComponent(cell).IsNull() || indices_.Find(packed) != nullptr) {
                continue;
            }

            Optional<uint16> corners[CandidateCorners];
            for (const CandidateNeighbor& neighbor : CandidateNeighbors) {
                const CandidateCornerHeights* found =
                    heights.Find(TerrainComponentKeys::Pack(cell + neighbor.offset));
                for (usize pair = 0; found != nullptr && pair < neighbor.pairCount; ++pair) {
                    const CandidateCornerPair& shared = neighbor.pairs[pair];
                    if (!corners[shared.cell].HasValue()) {
                        corners[shared.cell] = found->values[shared.neighbor];
                    }
                }
            }

            if (!TerrainMissingHeights::SpreadCorners(corners)) {
                continue;
            }

            TerrainAddCandidate candidate;
            candidate.key = cell;
            for (usize corner = 0; corner < CandidateCorners; ++corner) {
                // 번호의 아래 bit가 x, 위 bit가 y다.
                const double x = static_cast<double>(cell.x) + static_cast<double>(corner & 1);
                const double y = static_cast<double>(cell.y) + static_cast<double>(corner >> 1);
                candidate.corners[corner] =
                    Vec3d(x * static_cast<double>(quads), y * static_cast<double>(quads),
                          static_cast<double>(TerrainHeightCodec::ToLocalHeight(*corners[corner])));
            }

            if (auto pushed = candidates_.TryPushBack(candidate); !pushed) {
                return fail(pushed.Error());
            }

            if (auto indexed = indices_.Insert(packed, candidates_.Size() - 1); !indexed) {
                return fail(indexed.Error());
            }
        }
    }

    algo::Sort(candidates_.View(),
               [](const TerrainAddCandidate& left, const TerrainAddCandidate& right) noexcept {
                   return TerrainComponentKeys::Less(left.key, right.key);
               });
    for (usize index = 0; index < candidates_.Size(); ++index) {
        // 모두 이미 있는 키라 할당하지 않는다.
        *indices_.Find(TerrainComponentKeys::Pack(candidates_[index].key)) = index;
    }

    return Result<void>::Success();
}

void TerrainAddCandidates::Clear() noexcept {
    candidates_.Clear();
    indices_.Clear();
}

const TerrainAddCandidate* TerrainAddCandidates::Find(IntVec2 key) const noexcept {
    const usize* index = indices_.Find(TerrainComponentKeys::Pack(key));
    return index != nullptr ? &candidates_[*index] : nullptr;
}

Optional<TerrainAddCandidateHit>
TerrainAddCandidates::RayCast(const Vec3d& origin, const Vec3d& direction) const noexcept {
    Optional<TerrainAddCandidateHit> nearest;
    for (usize index = 0; index < candidates_.Size(); ++index) {
        const Vec3d(&corners)[CandidateCorners] = candidates_[index].corners;
        // UE와 같은 대각선(모서리 0과 3)으로 나눈다. 접힌 칸은 둘 다 맞을 수 있어 가까운 쪽을 쓴다.
        const Vec3d* const triangles[][3] = {{&corners[0], &corners[3], &corners[1]},
                                             {&corners[0], &corners[2], &corners[3]}};
        for (const auto& triangle : triangles) {
            double distance = 0.0;
            if (!CandidateHitTriangle(origin, direction, *triangle[0], *triangle[1], *triangle[2],
                                      distance) ||
                (nearest.HasValue() && nearest->distance <= distance)) {
                continue;
            }

            TerrainAddCandidateHit found;
            found.index = index;
            found.distance = distance;
            found.position = origin + direction * distance;
            nearest = found;
        }
    }

    return nearest;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
