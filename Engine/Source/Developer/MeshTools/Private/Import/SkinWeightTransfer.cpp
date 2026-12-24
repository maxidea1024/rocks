#include <MeshTools/Import/SkinWeightTransfer.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshTopologyIndex.h>
#include <SpatialIndex/LooseOctree.h>

// 스킨 가중치 옮기기다(Docs/Design/MeshEditor 11.3절 1).
namespace rocks {

namespace skin_weight_transfer {
namespace {

// 자리가 같다고 보는 축마다의 차이다(cm, UE UE_THRESH_POINTS_ARE_SAME).
constexpr double SamePositionTolerance = 0.00002;
// 가까운 정점을 찾는 상자의 가장 작은 반 변이다(cm, UE UE_KINDA_SMALL_NUMBER).
constexpr double MinimumSearchExtent = 1.e-4;
// 찾는 상자의 반 변을 전체 상자 반대각선에 대한 비율로 차례로 넓힌다(UE FindNearestVertexIndices).
constexpr double SearchExtentRatios[] = {0.005, 0.05, 0.10, 0.15, 0.20};

// 옥트리에는 전체 상자의 중심을 원점, 반대각선을 1로 바꾼 자리를 넣는다. 메시 크기나 원점에서의
// 거리와 관계없이 설정이 하나다. 루트 [-1, 1]이 모든 정점을 담는다. 노드는 정점이 몰린 곳에서만
// 나뉘므로 셀 크기는 나누는 한도일 뿐이다(먼 정점 하나가 상자를 키워도 나머지가 한 셀에 몰리지
// 않게 작게 둔다).
constexpr double SearchCellSize = 1.0 / 1048576.0;
constexpr uint32 SearchRootLevel = 21;
constexpr uint32 SearchMask = 1;
// 바꾼 자리의 반올림으로 경계의 정점을 놓치지 않게 넓히는 폭이다. 뒤에서 원래 자리로 다시 거른다.
constexpr double SearchSlack = 1.e-6;
// 후보를 거르는 하한이 반올림으로 참값을 넘어도 후보를 잃지 않게 두는 여유다(좌표 크기에 대한
// 비율).
constexpr double BoundSlackRatio = 1.e-12;

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

bool SamePositions(Span<const Vec3> left, Span<const Vec3> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

struct CenterBall {
    Vec3d center{};
    double radius = 0.0;
};

// 메시와 그 정점 → 삼각형 조회다.
struct Topology {
    explicit Topology(const MeshSource& source) noexcept
        : mesh(source), index(source.GetAllocator()), centers(source.GetAllocator()),
          around(source.GetAllocator()) {
    }

    // 정점 vertex를 쓰는 삼각형마다 visit(삼각형 번호)를 부른다(한 삼각형이 두 번 나올 수 있다).
    template <class Fn>
    void EachTriangle(uint32 vertex, Fn&& visit) const noexcept {
        for (const uint32 corner : index.VertexCorners(vertex)) {
            for (const uint32 triangle : index.CornerTriangles(corner)) {
                visit(triangle);
            }
        }
    }

    bool IsUsed(uint32 vertex) const noexcept {
        for (const uint32 corner : index.VertexCorners(vertex)) {
            if (!index.CornerTriangles(corner).IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    Vec3d CornerPosition(uint32 triangle, uint32 corner) const noexcept {
        const uint32 source = mesh.TriangleCorners()[triangle].corners[corner];
        return ToDouble(mesh.Positions()[mesh.CornerVertices()[source]]);
    }

    // centers와 around를 채운다(index를 만든 뒤).
    Result<void> BuildBounds() noexcept;

    const MeshSource& mesh;
    MeshTopologyIndex index;
    // 삼각형마다 세 꼭짓점의 중심이다.
    Array<Vec3d> centers;
    // 정점마다 그 정점을 쓰는 삼각형들의 중심을 감싸는 공이다.
    Array<CenterBall> around;
};

Result<void> Topology::BuildBounds() noexcept {
    const uint32 triangles = mesh.Count(MeshElement::Triangle);
    const uint32 vertices = mesh.Count(MeshElement::Vertex);
    if (auto reserved = centers.TryReserve(triangles); !reserved) {
        return reserved;
    }

    if (auto reserved = around.TryReserve(vertices); !reserved) {
        return reserved;
    }

    for (uint32 triangle = 0; triangle < triangles; ++triangle) {
        (void)centers.TryPushBack((CornerPosition(triangle, 0) + CornerPosition(triangle, 1) +
                                   CornerPosition(triangle, 2)) /
                                  3.0);
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        CenterBall ball;
        uint32 count = 0;
        EachTriangle(vertex, [&](uint32 triangle) noexcept {
            ball.center = ball.center + centers[triangle];
            ++count;
        });
        ball.center = count != 0 ? ball.center / static_cast<double>(count) : ball.center;
        EachTriangle(vertex, [&](uint32 triangle) noexcept {
            ball.radius = math::Max(ball.radius, Distance(ball.center, centers[triangle]));
        });
        (void)around.TryPushBack(ball);
    }

    return Result<void>::Success();
}

// 두 정점을 쓰는 삼각형 쌍 가운데 세 꼭짓점 거리 합이 가장 작은 값이다(UE
// GetSmallestDeltaBetweenTriangleLists). 거리 합은 두 삼각형 중심 거리의 3배보다 작을 수 없다. 그
// 하한이 limit(지금까지 찾은 가장 작은 값)을 slack 넘게 웃도는 쌍은 계산하지 않는다. 그래서 답이
// limit보다 크면 정확한 값이 아닐 수 있다(그래도 limit보다 크다).
double SmallestTriangleDelta(const Topology& rig, uint32 rigVertex, const Topology& geometry,
                             uint32 vertex, double limit, double slack) noexcept {
    double smallest = NumericLimits<double>::Max();
    const CenterBall& left = rig.around[rigVertex];
    const CenterBall& right = geometry.around[vertex];
    if (3.0 * (Distance(left.center, right.center) - left.radius - right.radius) > limit + slack) {
        return smallest;
    }

    rig.EachTriangle(rigVertex, [&](uint32 rigTriangle) noexcept {
        const Vec3d a = rig.CornerPosition(rigTriangle, 0);
        const Vec3d b = rig.CornerPosition(rigTriangle, 1);
        const Vec3d c = rig.CornerPosition(rigTriangle, 2);
        geometry.EachTriangle(vertex, [&](uint32 triangle) noexcept {
            if (3.0 * Distance(rig.centers[rigTriangle], geometry.centers[triangle]) >
                math::Min(smallest, limit) + slack) {
                return;
            }

            const double sum = Distance(a, geometry.CornerPosition(triangle, 0)) +
                               Distance(b, geometry.CornerPosition(triangle, 1)) +
                               Distance(c, geometry.CornerPosition(triangle, 2));
            smallest = math::Min(smallest, sum);
        });
    });
    return smallest;
}

// 두 메시를 감싼 상자로 바꾼 옥트리다(삼각형이 쓰는 rig 정점만 담는다).
struct VertexSearch {
    explicit VertexSearch(spatial::LooseOctree&& made) noexcept : tree(Move(made)) {
    }

    Vec3d Normalize(const Vec3d& position) const noexcept {
        return (position - center) * scale;
    }

    spatial::LooseOctree tree;
    Vec3d center{};
    // 반대각선 길이(cm)와 그 역수다. 모든 정점이 한 자리면 길이가 0이고 역수는 1로 둔다.
    double length = 0.0;
    double scale = 1.0;
    // 삼각형 거리 하한의 여유다(cm).
    double slack = 0.0;
};

Result<VertexSearch> BuildSearch(const Topology& rig, const Topology& geometry) noexcept {
    spatial::LooseOctreeConfig config;
    config.minCellSize = SearchCellSize;
    config.initialRootLevel = SearchRootLevel;
    config.maxRootLevel = SearchRootLevel;
    const uint32 count = rig.mesh.Count(MeshElement::Vertex);
    config.maxProxies = count;
    auto made = spatial::LooseOctree::TryCreate(config, rig.mesh.GetAllocator());
    if (!made) {
        return Result<VertexSearch>::Failure(made.Error());
    }

    VertexSearch search(Move(made.Value()));
    Vec3d low = ToDouble(rig.mesh.Positions()[0]);
    Vec3d high = low;
    for (const MeshSource* mesh : {&rig.mesh, &geometry.mesh}) {
        for (const Vec3& point : mesh->Positions()) {
            const Vec3d position = ToDouble(point);
            low = Vec3d(math::Min(low.x, position.x), math::Min(low.y, position.y),
                        math::Min(low.z, position.z));
            high = Vec3d(math::Max(high.x, position.x), math::Max(high.y, position.y),
                         math::Max(high.z, position.z));
        }
    }

    // UE의 옥트리 루트는 가장 긴 축에 맞춘 정육면체다.
    const Vec3d extent = (high - low) * 0.5;
    const double half = math::Max(extent.x, math::Max(extent.y, extent.z));
    search.center = low + extent;
    search.length = Vec3d(half, half, half).Length();
    if (search.length > 0.0) {
        search.scale = 1.0 / search.length;
    }

    search.slack = (search.center.Length() + search.length) * BoundSlackRatio;

    if (auto reserved = search.tree.TryReserve(count); !reserved) {
        return Result<VertexSearch>::Failure(reserved.Error());
    }

    for (uint32 vertex = 0; vertex < count; ++vertex) {
        if (!rig.IsUsed(vertex)) {
            continue;
        }

        const Vec3d position = search.Normalize(ToDouble(rig.mesh.Positions()[vertex]));
        spatial::SpatialProxyDesc desc;
        desc.bounds = Box<double>(position, position);
        desc.filterMask = SearchMask;
        desc.userValue = vertex;
        if (auto added = search.tree.TryAdd(desc); !added) {
            return Result<VertexSearch>::Failure(added.Error());
        }
    }

    return Result<VertexSearch>::Success(Move(search));
}

// position에서 축마다 extent 안에 있는 rig 정점 가운데 규칙에 맞는 하나다(없으면 MeshNoIndex).
Result<uint32> FindBest(const VertexSearch& search, const spatial::LooseOctreeReader& reader,
                        const Topology& rig, const Topology& geometry, uint32 vertex,
                        double extent) noexcept {
    const Vec3d position = ToDouble(geometry.mesh.Positions()[vertex]);
    const Vec3d middle = search.Normalize(position);
    const double reach = extent * search.scale + SearchSlack;
    const Vec3d half(reach, reach, reach);
    uint32 best = MeshNoIndex;
    double bestDelta = 0.0;
    auto queried = reader.QueryBox(
        Box<double>(middle - half, middle + half), SearchMask,
        [&](const spatial::SpatialProxyHit& hit) noexcept {
            const uint32 candidate = static_cast<uint32>(hit.userValue);
            const Vec3d offset = ToDouble(rig.mesh.Positions()[candidate]) - position;
            if (math::Abs(offset.x) > extent || math::Abs(offset.y) > extent ||
                math::Abs(offset.z) > extent) {
                return spatial::QueryControl::Continue;
            }

            const double limit = best == MeshNoIndex ? NumericLimits<double>::Max() : bestDelta;
            const double delta =
                SmallestTriangleDelta(rig, candidate, geometry, vertex, limit, search.slack);
            if (best == MeshNoIndex || delta < bestDelta ||
                (delta == bestDelta && candidate < best)) {
                best = candidate;
                bestDelta = delta;
            }

            return spatial::QueryControl::Continue;
        });
    return queried ? Result<uint32>::Success(best) : Result<uint32>::Failure(queried.Error());
}

// geometry 정점마다 맞는 rig 정점을 out에 채우고(없으면 MeshNoIndex), 삼각형이 쓰는데도 찾지 못한
// 수를 돌려준다.
Result<uint32> MatchVertices(const MeshSource& rigMesh, const MeshSource& geometryMesh,
                             Array<uint32>& out) noexcept {
    const uint32 count = geometryMesh.Count(MeshElement::Vertex);
    if (auto reserved = out.TryReserve(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (SamePositions(rigMesh.Positions(), geometryMesh.Positions())) {
        for (uint32 vertex = 0; vertex < count; ++vertex) {
            (void)out.TryPushBack(vertex);
        }

        return Result<uint32>::Success(0);
    }

    Topology rig(rigMesh);
    Topology geometry(geometryMesh);
    if (auto built = rig.index.Build(rigMesh); !built) {
        return Result<uint32>::Failure(built.Error());
    }

    if (auto built = geometry.index.Build(geometryMesh); !built) {
        return Result<uint32>::Failure(built.Error());
    }

    for (Topology* topology : {&rig, &geometry}) {
        if (auto built = topology->BuildBounds(); !built) {
            return Result<uint32>::Failure(built.Error());
        }
    }

    auto made = BuildSearch(rig, geometry);
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    VertexSearch& search = made.Value();
    const spatial::SpatialReadScope read(search.tree);
    const spatial::LooseOctreeReader reader = read.Reader();
    uint32 unmatched = 0;
    for (uint32 vertex = 0; vertex < count; ++vertex) {
        if (!geometry.IsUsed(vertex)) {
            (void)out.TryPushBack(MeshNoIndex);
            continue;
        }

        auto found = FindBest(search, reader, rig, geometry, vertex, SamePositionTolerance);
        for (usize pass = 0; found && found.Value() == MeshNoIndex &&
                             pass < sizeof(SearchExtentRatios) / sizeof(SearchExtentRatios[0]);
             ++pass) {
            const double extent =
                math::Max(MinimumSearchExtent, search.length * SearchExtentRatios[pass]);
            found = FindBest(search, reader, rig, geometry, vertex, extent);
        }

        if (!found) {
            return Result<uint32>::Failure(found.Error());
        }

        unmatched += found.Value() == MeshNoIndex ? 1 : 0;
        (void)out.TryPushBack(found.Value());
    }

    return Result<uint32>::Success(unmatched);
}

} // namespace
} // namespace skin_weight_transfer

Result<uint32> TransferSkinWeights(const MeshSource& rig, MeshSource& geometry) noexcept {
    using namespace skin_weight_transfer;
    const uint32 base = rig.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    if (base == MeshNoAttribute || rig.AttributeInfo(base).type != MeshValueType::BoneInfluences ||
        rig.Count(MeshElement::Triangle) == 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    Array<uint32> matches(geometry.GetAllocator());
    auto unmatched = MatchVertices(rig, geometry, matches);
    if (!unmatched) {
        return unmatched;
    }

    for (uint32 attribute = 0; attribute < rig.AttributeCount(); ++attribute) {
        const MeshAttributeInfo info = rig.AttributeInfo(attribute);
        if (info.type != MeshValueType::BoneInfluences) {
            continue;
        }

        uint32 key = geometry.FindAttribute(MeshElement::Vertex, info.name);
        if (key == MeshNoAttribute) {
            auto added = geometry.AddAttribute(MeshElement::Vertex, info.name,
                                               MeshValueType::BoneInfluences, 1);
            if (!added) {
                return added;
            }

            key = added.Value();
        }

        for (uint32 vertex = 0; vertex < matches.Size(); ++vertex) {
            constexpr BoneInfluence Fallback{0, BoneWeightTotal};
            const Span<const BoneInfluence> influences =
                matches[vertex] == MeshNoIndex ? Span<const BoneInfluence>(&Fallback, 1)
                                               : rig.Influences(attribute, matches[vertex]);
            if (auto set = geometry.SetInfluences(key, vertex, influences); !set) {
                return Result<uint32>::Failure(set.Error());
            }
        }
    }

    return unmatched;
}

void RemoveSkinWeights(MeshSource& mesh) noexcept {
    for (uint32 attribute = mesh.AttributeCount(); attribute-- > 0;) {
        if (mesh.AttributeInfo(attribute).type == MeshValueType::BoneInfluences) {
            mesh.RemoveAttribute(attribute);
        }
    }
}

} // namespace rocks
