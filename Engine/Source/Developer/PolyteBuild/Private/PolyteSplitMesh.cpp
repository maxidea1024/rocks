#include "PolyteSplitMesh.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshReduction/MeshVertexOrder.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_split_mesh {

// 한 평면으로 보는 두 법선의 cos이다(UE).
constexpr float FlatCosine = 0.999f;
// 이보다 작은 cotangent 합이면 뒤집는다(UE).
constexpr float FlipWeight = -1.0e-6f;
// 한 번 나눈 뒤 뒤집는 횟수의 한도다. 평면에서는 늘 끝나지만 조금 휜 면은 증명할 수 없어 둔다.
constexpr uint32 MaxFlips = 4096;
// 보간하는 속성 수의 상한이다(PolyteVertexFormat).
constexpr uint32 MaxAttributes =
    PolyteVertexFormat::NormalValues + PolyteVertexFormat::TangentValues +
    PolyteVertexFormat::ColorValues + PolyteMaxTexCoords * PolyteVertexFormat::UvValues;

struct PlacedEdge {
    uint32 low = 0;
    uint32 high = 0;
    uint32 half = 0;
    // 작은 자리에서 큰 자리로 간다.
    bool forward = false;

    bool operator<(const PlacedEdge& other) const noexcept {
        return low != other.low     ? low < other.low
               : high != other.high ? high < other.high
                                    : half < other.half;
    }
};

Vec3 FaceNormal(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
    const Vec3 face = Cross(b - a, c - a);
    const float length = face.Length();
    return length > 0.0f ? face / length : Vec3{};
}

// 맞은편 변을 보는 각의 cotangent다.
float OppositeCotangent(const Vec3& a, const Vec3& b, const Vec3& opposite) noexcept {
    const Vec3 toA = a - opposite;
    const Vec3 toB = b - opposite;
    const float area = Cross(toA, toB).Length();
    return area > 0.0f ? Dot(toA, toB) / area : 0.0f;
}

} // namespace polyte_split_mesh

} // namespace

Result<void> SplitMesh::Prepare(Span<const PolyteHeightMap* const> sectionMaps,
                                uint32 uvAt) noexcept {
    maps = sectionMaps;
    heightUvAt = uvAt;
    const uint32 triangles = work.TriangleCount();
    if (!sections.TryResize(triangles) || !states.TryResize(triangles) ||
        !splits.TryResize(triangles) || !displacements.TryResize(work.VertexCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        sections[triangle] = static_cast<uint16>(work.Section(work.indices[triangle * 3]));
    }

    // 정점은 한 섹션만 쓴다(BuildWorkMesh).
    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        const PolyteHeightMap* const map = MapOf(triangle);
        if (map == nullptr) {
            continue;
        }

        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = work.indices[triangle * 3 + corner];
            displacements[vertex] =
                BlendedNormal(Normal(vertex)) * map->Displacement(HeightUv(vertex));
        }

        if (auto queued = Enqueue(triangle); !queued) {
            return queued;
        }
    }

    return BuildAdjacency();
}

Result<void> SplitMesh::BuildAdjacency() noexcept {
    using namespace polyte_split_mesh;
    Allocator& allocator = adjacent.GetAllocator();
    Array<uint32> places(allocator);
    Array<PlacedEdge> edges(allocator);
    const uint32 halves = static_cast<uint32>(work.indices.Size());
    if (!places.TryResize(work.positions.Size()) || !edges.TryReserve(halves) ||
        !adjacent.TryResize(halves)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto found = FindSharedPositions(work.positions.View(), places.View()); !found) {
        return found;
    }

    for (uint32 half = 0; half < halves; ++half) {
        const uint32 from = places[work.indices[half]];
        const uint32 to = places[work.indices[NextHalf(half)]];
        (void)edges.TryPushBack(
            PlacedEdge{math::Min(from, to), math::Max(from, to), half, from < to});
    }

    edges.Sort();
    for (usize begin = 0; begin < edges.Size();) {
        usize end = begin + 1;
        while (end < edges.Size() && edges[end].low == edges[begin].low &&
               edges[end].high == edges[begin].high) {
            ++end;
        }

        const PlacedEdge& first = edges[begin];
        if (end - begin == 1) {
            adjacent[first.half] = OpenEdge;
        } else if (end - begin == 2 && first.forward != edges[begin + 1].forward) {
            Link(first.half, edges[begin + 1].half);
        } else {
            for (usize index = begin; index < end; ++index) {
                adjacent[edges[index].half] = LockedEdge;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

void SplitMesh::Link(uint32 half, uint32 other) noexcept {
    adjacent[half] = other;
    if (other < LockedEdge) {
        adjacent[other] = half;
    }
}

Result<void> SplitMesh::Enqueue(uint32 triangle) noexcept {
    if (states[triangle] == SplitState::Queued) {
        return Result<void>::Success();
    }

    states[triangle] = SplitState::Queued;
    return queue.TryPushBack(triangle);
}

Result<uint32> SplitMesh::AddVertex(const uint32* corners, const Vec3& weights,
                                    const Vec3* position, const PolyteHeightMap* map) noexcept {
    using namespace polyte_split_mesh;
    const uint32 stride = work.format.Stride();
    float values[MaxAttributes] = {};
    Vec3 blended{};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const float weight = weights[corner];
        const float* const source = work.attributes.Data() + usize{corners[corner]} * stride;
        for (uint32 index = 0; index < stride; ++index) {
            values[index] += source[index] * weight;
        }

        blended += work.positions[corners[corner]] * weight;
    }

    const uint32 vertex = work.VertexCount();
    if (!work.positions.TryPushBack(position != nullptr ? *position : blended) ||
        !work.attributes.TryAppend(Span<const float>(values, stride)) ||
        !displacements.TryPushBack(Vec3{})) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    if (map != nullptr) {
        displacements[vertex] = BlendedNormal(Normal(vertex)) * map->Displacement(HeightUv(vertex));
    }

    return Result<uint32>::Success(vertex);
}

// source와 섹션이 같은 삼각형을 더한다. 번호와 이웃은 부르는 쪽이 채운다.
Result<uint32> SplitMesh::AddTriangle(uint32 source) noexcept {
    const uint32 triangle = work.TriangleCount();
    const uint32 corners[3] = {};
    const uint32 open[3] = {OpenEdge, OpenEdge, OpenEdge};
    const uint16 section = sections[source];
    if (!work.indices.TryAppend(corners) || !adjacent.TryAppend(open) ||
        !sections.TryPushBack(section) || !states.TryPushBack(SplitState::Settled) ||
        !splits.TryPushBack(Vec3{})) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(triangle);
}

bool SplitMesh::CanFlip(uint32 half) const noexcept {
    using namespace polyte_split_mesh;
    const uint32 other = adjacent[half];
    if (other >= LockedEdge || work.indices[half] != work.indices[NextHalf(other)] ||
        work.indices[NextHalf(half)] != work.indices[other] ||
        sections[half / 3] != sections[other / 3]) {
        return false;
    }

    const Vec3 normal =
        FaceNormal(Position(half), Position(NextHalf(half)), Position(PreviousHalf(half)));
    const Vec3 across =
        FaceNormal(Position(other), Position(NextHalf(other)), Position(PreviousHalf(other)));
    return Dot(normal, across) > FlatCosine;
}

/*
         c                  c
        / \                /|\
       /   \              / | \
      a ─── b     →      a  |  b
       \   /              \ | /
        \ /                \|/
         d                  d
*/
bool SplitMesh::Flip(uint32 half) noexcept {
    using namespace polyte_split_mesh;
    if (!CanFlip(half)) {
        return false;
    }

    const uint32 other = adjacent[half];
    const uint32 edges[4] = {NextHalf(half), PreviousHalf(half), NextHalf(other),
                             PreviousHalf(other)};
    const uint32 a = work.indices[half];
    const uint32 b = work.indices[edges[0]];
    const uint32 c = work.indices[edges[1]];
    const uint32 d = work.indices[edges[3]];
    const Vec3& atA = work.positions[a];
    const Vec3& atB = work.positions[b];
    const Vec3& atC = work.positions[c];
    const Vec3& atD = work.positions[d];
    if (OppositeCotangent(atA, atB, atC) + OppositeCotangent(atA, atB, atD) >= FlipWeight) {
        return false;
    }

    // 뒤집은 두 삼각형도 같은 쪽을 봐야 한다.
    const Vec3 normal = FaceNormal(atA, atB, atC);
    if (Dot(Cross(atD - atC, atB - atC), normal) <= 0.0f ||
        Dot(Cross(atC - atD, atA - atD), normal) <= 0.0f) {
        return false;
    }

    // b→c, c→a, a→d, d→b의 이웃이다.
    const uint32 around[4] = {adjacent[edges[0]], adjacent[edges[1]], adjacent[edges[2]],
                              adjacent[edges[3]]};
    const uint32 first = half / 3 * 3;
    const uint32 second = other / 3 * 3;
    // 두 삼각형의 첫 변이 새 변 c–d다.
    const uint32 firstCorners[3] = {c, d, b};
    const uint32 secondCorners[3] = {d, c, a};
    for (uint32 corner = 0; corner < 3; ++corner) {
        work.indices[first + corner] = firstCorners[corner];
        work.indices[second + corner] = secondCorners[corner];
    }

    Link(first, second);
    Link(first + 1, around[3]);
    Link(first + 2, around[0]);
    Link(second + 1, around[1]);
    Link(second + 2, around[2]);
    return true;
}

Result<void> SplitMesh::RestoreDelaunay() noexcept {
    for (uint32 flips = 0; !flips_.IsEmpty();) {
        const uint32 half = flips_.Last();
        (void)flips_.TryPopBack();
        const uint32 other = adjacent[half];
        if (flips == polyte_split_mesh::MaxFlips || !Flip(half)) {
            continue;
        }

        ++flips;
        const uint32 first = half / 3;
        const uint32 second = other / 3;
        if (!Enqueue(first) || !Enqueue(second) || !flips_.TryPushBack(first * 3 + 1) ||
            !flips_.TryPushBack(first * 3 + 2) || !flips_.TryPushBack(second * 3 + 1) ||
            !flips_.TryPushBack(second * 3 + 2)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

/*
         c                  c
        / \                /|\
       /   \              / | \
      a ─── b     →      a ─n─ b
       \   /              \ | /
        \ /                \|/
         d                  d
*/
Result<void> SplitMesh::SplitEdge(uint32 half, float weight) noexcept {
    const uint32 other = adjacent[half];
    const uint32 sides = other == OpenEdge ? 1 : 2;
    const uint32 halves[2] = {half, other};
    // 양쪽이 정점을 함께 쓰지 않으면(UV나 섹션의 경계) 새 정점도 양쪽에 하나씩이다.
    const bool shared = sides == 2 && work.indices[half] == work.indices[NextHalf(other)] &&
                        work.indices[NextHalf(half)] == work.indices[other];
    // 두 자리가 bit까지 같도록 한 번만 구한다.
    const Vec3 position = Position(half) * weight + Position(NextHalf(half)) * (1.0f - weight);
    uint32 middles[2] = {};
    for (uint32 side = 0; side < sides; ++side) {
        if (side == 1 && shared) {
            middles[1] = middles[0];
            continue;
        }

        const uint32 from = halves[side];
        const uint32 corners[3] = {work.indices[from], work.indices[NextHalf(from)],
                                   work.indices[from]};
        const float along = side == 0 ? weight : 1.0f - weight;
        auto added = AddVertex(corners, Vec3(along, side == 0 ? 1.0f - weight : weight, 0.0f),
                               &position, MapOf(from / 3));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        middles[side] = added.Value();
    }

    uint32 olds[2] = {};
    uint32 news[2] = {};
    for (uint32 side = 0; side < sides; ++side) {
        olds[side] = halves[side] / 3;
        auto added = AddTriangle(olds[side]);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        news[side] = added.Value();
    }

    for (uint32 side = 0; side < sides; ++side) {
        const uint32 from = halves[side];
        const uint32 corners[3] = {work.indices[from], work.indices[NextHalf(from)],
                                   work.indices[PreviousHalf(from)]};
        const uint32 ahead = adjacent[NextHalf(from)];
        const uint32 behind = adjacent[PreviousHalf(from)];
        const uint32 kept = olds[side] * 3;
        const uint32 made = news[side] * 3;
        // 옛 삼각형은 n, b, c이고 새 삼각형은 a, n, c다.
        work.indices[kept] = middles[side];
        work.indices[kept + 1] = corners[1];
        work.indices[kept + 2] = corners[2];
        work.indices[made] = corners[0];
        work.indices[made + 1] = middles[side];
        work.indices[made + 2] = corners[2];
        // n→b는 맞은편의 (새) b→n과, a→n은 맞은편의 (옛) n→a와 만난다.
        adjacent[kept] = sides == 2 ? news[1 - side] * 3 : OpenEdge;
        adjacent[made] = sides == 2 ? olds[1 - side] * 3 : OpenEdge;
        Link(kept + 1, ahead);
        Link(made + 2, behind);
        Link(kept + 2, made + 1);
        if (!Enqueue(olds[side]) || !Enqueue(news[side]) || !flips_.TryPushBack(kept + 1) ||
            !flips_.TryPushBack(made + 2)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return RestoreDelaunay();
}

Result<void> SplitMesh::SplitInside(uint32 triangle, const Vec3& weights) noexcept {
    const uint32 corners[3] = {work.indices[triangle * 3], work.indices[triangle * 3 + 1],
                               work.indices[triangle * 3 + 2]};
    const uint32 around[3] = {adjacent[triangle * 3], adjacent[triangle * 3 + 1],
                              adjacent[triangle * 3 + 2]};
    auto middle = AddVertex(corners, weights, nullptr, MapOf(triangle));
    if (!middle) {
        return Result<void>::Failure(middle.Error());
    }

    uint32 made[3] = {triangle, 0, 0};
    for (uint32 index = 1; index < 3; ++index) {
        auto added = AddTriangle(triangle);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        made[index] = added.Value();
    }

    for (uint32 index = 0; index < 3; ++index) {
        const uint32 first = made[index] * 3;
        work.indices[first] = corners[index];
        work.indices[first + 1] = corners[(index + 1) % 3];
        work.indices[first + 2] = middle.Value();
        Link(first, around[index]);
        adjacent[first + 1] = made[(index + 1) % 3] * 3 + 2;
        adjacent[first + 2] = made[(index + 2) % 3] * 3 + 1;
        if (!Enqueue(made[index]) || !flips_.TryPushBack(first)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return RestoreDelaunay();
}

Result<void> SplitMesh::Split(uint32 triangle) noexcept {
    const Vec3 weights = splits[triangle];
    for (uint32 edge = 0; edge < 3; ++edge) {
        // 변의 맞은편 꼭짓점의 몫이 0이면 그 변 위다.
        if (weights[(edge + 2) % 3] == 0.0f) {
            return SplitEdge(triangle * 3 + edge, weights[edge]);
        }
    }

    return SplitInside(triangle, weights);
}

} // namespace rocks::polyte_build
