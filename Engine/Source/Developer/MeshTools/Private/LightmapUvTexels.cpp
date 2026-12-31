#include "LightmapUvScan.h"
#include "MeshBuildInternal.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <MeshTools/LightmapUvTexels.h>
#include <MeshTools/StaticMeshBuilder.h>

namespace rocks {

namespace lightmap_uv_texels_file {

namespace {

using namespace lightmap_uv;

// 생성기 래스터의 고정 소수 한 칸이다(texel).
constexpr double RasterStep = 1.0 / 16.0;
// half UV의 0.5–1에서 반올림 오차의 상한이다(UV 단위).
constexpr double HalfUvError = 1.0 / 4096.0;
// 읽는 거리에서 빼는 여유의 상한이다(texel). 1/2보다 작아야 texel 경계에서 맞닿은 두 chart가 양쪽
// texel을 함께 읽는다.
constexpr double MaxReadSlack = 31.0 / 64.0;
// 겹침과 여백이 저마다 살펴보는 줄과 칸의 상한이다. 깨끗한 UV는 가장 큰 격자(2²⁴칸)에서도 삼각형이
// 수백만 개가 되기 전에는 닿지 않는다.
constexpr uint64 DefaultWorkLimit = uint64{1} << 27;

// 위치를 훑는 정렬 키의 계수다. 한 축이 일정한 메시도 키가 퍼진다(FindOverlappingWedges와 같다).
constexpr float SortKeyX = 0.30f;
constexpr float SortKeyY = 0.33f;
constexpr float SortKeyZ = 0.37f;

// 격자와 그 안에 UV를 놓는 자리다.
struct Placement {
    uint32 side = 0;
    double scale = 0.0;
    double offset = 0.0;

    static Placement Of(uint32 resolution) noexcept {
        const uint32 border = resolution > 2 ? 1 : 0;
        return Placement{resolution, static_cast<double>(resolution - 2 * border),
                         static_cast<double>(border)};
    }

    UvTriangle Texels(const UvTriangle& tri) const noexcept {
        return ToTexels(tri, scale, offset);
    }

    usize TexelCount() const noexcept {
        return static_cast<usize>(side) * side;
    }

    usize Index(uint32 row, uint32 column) const noexcept {
        return static_cast<usize>(row) * side + column;
    }
};

// 정점들을 이어 chart를 만드는 서로소 집합이다. 번호는 묶음에서 가장 작은 정점이다.
class ChartSets {
public:
    explicit ChartSets(Allocator& allocator) noexcept : parents_(allocator) {
    }

    Result<void> Reset(usize vertices) noexcept {
        if (auto sized = parents_.TryResize(vertices); !sized) {
            return sized;
        }

        for (usize vertex = 0; vertex < vertices; ++vertex) {
            parents_[vertex] = static_cast<uint32>(vertex);
        }

        return Result<void>::Success();
    }

    uint32 Find(uint32 vertex) noexcept {
        while (parents_[vertex] != vertex) {
            parents_[vertex] = parents_[parents_[vertex]];
            vertex = parents_[vertex];
        }

        return vertex;
    }

    void Join(uint32 a, uint32 b) noexcept {
        const uint32 first = Find(a);
        const uint32 second = Find(b);
        parents_[math::Max(first, second)] = math::Min(first, second);
    }

    Allocator& GetAllocator() const noexcept {
        return parents_.GetAllocator();
    }

private:
    Array<uint32> parents_;
};

struct VertexKey {
    float key = 0.0f;
    uint32 vertex = 0;
};

// 같은 자리에 있고 UV도 같은 정점을 잇는다. UV는 양쪽이 따로 반올림한 만큼 다를 수 있다.
Result<void> JoinSeams(const LightmapUvSurface& surface, const Placement& place,
                       ChartSets& charts) noexcept {
    Array<VertexKey> sorted(charts.GetAllocator());
    if (auto reserved = sorted.TryReserve(surface.positions.Size()); !reserved) {
        return reserved;
    }

    for (usize vertex = 0; vertex < surface.positions.Size(); ++vertex) {
        const Vec3& at = surface.positions[vertex];
        const float key = SortKeyX * at.x + SortKeyY * at.y + SortKeyZ * at.z;
        // 유한하지 않은 정점은 어느 것과도 같지 않다.
        if (math::IsFinite(key)) {
            (void)sorted.TryPushBack(VertexKey{key, static_cast<uint32>(vertex)});
        }
    }

    algo::Sort(sorted.View(), [](const VertexKey& a, const VertexKey& b) noexcept {
        return a.key < b.key || (a.key == b.key && a.vertex < b.vertex);
    });

    const double limit = RasterStep / place.scale + 2.0 * HalfUvError;
    const auto isSameUv = [&](const Vec2& a, const Vec2& b) noexcept {
        return math::Abs(static_cast<double>(a.x) - b.x) <= limit &&
               math::Abs(static_cast<double>(a.y) - b.y) <= limit;
    };
    for (usize i = 0; i < sorted.Size(); ++i) {
        const uint32 vertex = sorted[i].vertex;
        for (usize j = i + 1;
             j < sorted.Size() && sorted[j].key - sorted[i].key <= MeshPointsSameThreshold; ++j) {
            const uint32 other = sorted[j].vertex;
            if (mesh_build::PointsEqual(surface.positions[vertex], surface.positions[other],
                                        MeshPointsSameThreshold) &&
                isSameUv(surface.uvs[vertex], surface.uvs[other])) {
                charts.Join(vertex, other);
            }
        }
    }

    return Result<void>::Success();
}

// 표시와 그 수를 함께 고친다. 먼저 한 표시가 남는다.
void Mark(LightmapUvTexels& out, usize index, LightmapUvTexel kind) noexcept {
    if (out.texels[index] != LightmapUvTexel::Clean) {
        return;
    }

    out.texels[index] = kind;
    ++(kind == LightmapUvTexel::Overlapping ? out.overlappingCount : out.crowdedCount);
}

// 두 번 덮인 texel을 표시한다. owners는 0으로 시작한다. 너무 많이 겹쳐 멈췄으면 거짓이다.
bool MarkCovered(const UvMesh& mesh, const Placement& place, uint64 workLimit,
                 Array<uint32>& owners, LightmapUvTexels& out) noexcept {
    uint64 visited = 0;
    for (uint32 triangle = 0; triangle < mesh.TriangleCount(); ++triangle) {
        VisitCoveredTexels<EdgeCenters::OneSide>(place.Texels(mesh.Triangle(triangle)), place.side,
                                                 visited, [&](uint32 row, uint32 column) noexcept {
                                                     const usize index = place.Index(row, column);
                                                     if (owners[index] != 0) {
                                                         Mark(out, index,
                                                              LightmapUvTexel::Overlapping);
                                                     }

                                                     owners[index] = 1;
                                                 });
        if (visited > workLimit) {
            return false;
        }
    }

    return true;
}

// 겹친 삼각형의 무게중심이 놓인 texel을 표시한다.
void MarkCentroids(const UvMesh& mesh, const Placement& place, Span<const uint8> marked,
                   LightmapUvTexels& out) noexcept {
    const auto texelOf = [&](double uv) noexcept {
        return static_cast<uint32>(place.offset +
                                   math::Clamp(uv * place.scale, 0.0, place.scale - 1.0));
    };
    for (uint32 triangle = 0; triangle < mesh.TriangleCount(); ++triangle) {
        const UvTriangle uvs = mesh.Triangle(triangle);
        if (marked[triangle] != 0 && IsFinite(uvs)) {
            const UvPoint center = Centroid(uvs);
            Mark(out, place.Index(texelOf(center.y), texelOf(center.x)),
                 LightmapUvTexel::Overlapping);
        }
    }
}

// 겹친 texel을 표시한다. 너무 많이 겹쳐 멈췄으면 거짓이다.
Result<bool> MarkOverlaps(const UvMesh& mesh, const Placement& place, uint64 workLimit,
                          Array<uint32>& owners, LightmapUvTexels& out) noexcept {
    bool isOutside = false;
    for (uint32 triangle = 0; triangle < mesh.TriangleCount(); ++triangle) {
        isOutside |= IsOutOfRange(mesh.Triangle(triangle));
    }

    if (isOutside) {
        return Result<bool>::Success(MarkCovered(mesh, place, workLimit, owners, out));
    }

    Allocator& scratch = out.texels.GetAllocator();
    Array<uint8> marked(scratch);
    if (auto sized = marked.TryResize(mesh.TriangleCount()); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    const auto overlaps = FindUvOverlap(mesh, scratch, marked.View());
    if (!overlaps) {
        return Result<bool>::Failure(overlaps.Error());
    }

    if (!overlaps.Value()) {
        return Result<bool>::Success(true);
    }

    const bool finished = MarkCovered(mesh, place, workLimit, owners, out);
    if (out.overlappingCount == 0) {
        MarkCentroids(mesh, place, marked.View(), out);
    }

    return Result<bool>::Success(finished);
}

// 두 chart가 읽는 texel을 표시한다. owners는 0으로 시작하고, 처음 읽은 chart의 번호 + 1을 담는다.
Result<void> MarkCrowded(const LightmapUvSurface& surface, const UvMesh& mesh,
                         const Placement& place, uint64 workLimit, Array<uint32>& owners,
                         LightmapUvTexels& out) noexcept {
    ChartSets charts(out.texels.GetAllocator());
    if (auto reset = charts.Reset(surface.positions.Size()); !reset) {
        return reset;
    }

    // UV 넓이가 0인 삼각형도 양쪽을 잇는다(생성기와 같다).
    for (usize corner = 0; corner < surface.indices.Size(); corner += 3) {
        charts.Join(surface.indices[corner], surface.indices[corner + 1]);
        charts.Join(surface.indices[corner], surface.indices[corner + 2]);
    }

    if (auto joined = JoinSeams(surface, place, charts); !joined) {
        return joined;
    }

    const double reach = 1.0 - math::Min(RasterStep + place.side * HalfUvError, MaxReadSlack);
    uint64 visited = 0;
    for (uint32 triangle = 0; triangle < mesh.TriangleCount(); ++triangle) {
        const UvTriangle uvs = mesh.Triangle(triangle);
        if (TwiceArea(uvs) == 0.0) {
            continue;
        }

        const uint32 chart = charts.Find(mesh.indices[3 * static_cast<usize>(triangle)]) + 1;
        VisitReadTexels(place.Texels(uvs), place.side, reach, visited,
                        [&](uint32 row, uint32 column) noexcept {
                            uint32& owner = owners[place.Index(row, column)];
                            if (owner == 0) {
                                owner = chart;
                            } else if (owner != chart) {
                                Mark(out, place.Index(row, column), LightmapUvTexel::Crowded);
                            }
                        });
        if (visited > workLimit) {
            break;
        }
    }

    return Result<void>::Success();
}

bool IsValid(const LightmapUvSurface& surface, uint32 resolution) noexcept {
    if (resolution == 0 || resolution > LightmapUvTexelsMaxResolution ||
        surface.positions.Size() != surface.uvs.Size() || surface.indices.Size() % 3 != 0) {
        return false;
    }

    for (const uint32 index : surface.indices) {
        if (index >= surface.positions.Size()) {
            return false;
        }
    }

    return true;
}

Result<void> FindTexels(const LightmapUvSurface& surface, const Placement& place, uint64 workLimit,
                        LightmapUvTexels& out) noexcept {
    const UvMesh mesh{surface.uvs, surface.indices};
    Array<uint32> owners(out.texels.GetAllocator());
    Result<void> ready = out.texels.TryResize(place.TexelCount());
    if (ready) {
        ready = owners.TryResize(place.TexelCount());
    }

    if (!ready) {
        return ready;
    }

    const auto finished = MarkOverlaps(mesh, place, workLimit, owners, out);
    if (!finished || !finished.Value()) {
        return finished ? Result<void>::Success() : Result<void>::Failure(finished.Error());
    }

    for (uint32& owner : owners) {
        owner = 0;
    }

    return MarkCrowded(surface, mesh, place, workLimit, owners, out);
}

} // namespace

} // namespace lightmap_uv_texels_file

using namespace lightmap_uv_texels_file;

Result<void> lightmap_uv::FindTexelsWithin(const LightmapUvSurface& surface, uint32 resolution,
                                           uint64 workLimit, LightmapUvTexels& out) noexcept {
    const auto clear = [&out]() noexcept {
        out.texels.Clear();
        out.resolution = 0;
        out.overlappingCount = 0;
        out.crowdedCount = 0;
    };
    clear();
    if (!IsValid(surface, resolution)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.resolution = resolution;
    Result<void> found = FindTexels(surface, Placement::Of(resolution), workLimit, out);
    if (!found) {
        clear();
    }

    return found;
}

Result<void> FindLightmapUvTexels(const LightmapUvSurface& surface, uint32 resolution,
                                  LightmapUvTexels& out) noexcept {
    return lightmap_uv::FindTexelsWithin(surface, resolution, DefaultWorkLimit, out);
}

} // namespace rocks
