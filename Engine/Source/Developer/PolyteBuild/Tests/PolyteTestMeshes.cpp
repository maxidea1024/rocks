#include "PolyteTestMeshes.h"

#include "../Private/PolytePlacement.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <MeshReduction/MeshVertexOrder.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

namespace rocks::polyte_test {

namespace {

constexpr float SphereRadius = 100.0f;
constexpr float TorusMajor = 100.0f;
constexpr float TorusMinor = 30.0f;
constexpr float BoxHalf = 100.0f;

void AddVertex(TestMesh& mesh, const Vec3& position, const Vec3& normal, const Vec2& uv) {
    CHECK(mesh.positions.TryPushBack(position));
    CHECK(mesh.normals.TryPushBack(normal));
    CHECK(mesh.texCoords.TryPushBack(uv));
}

void AddTriangle(TestMesh& mesh, uint32 a, uint32 b, uint32 c, uint32 section) {
    CHECK(mesh.indices.TryPushBack(a));
    CHECK(mesh.indices.TryPushBack(b));
    CHECK(mesh.indices.TryPushBack(c));
    CHECK(mesh.sections.TryPushBack(static_cast<uint16>(section)));
}

// 가로 columns칸, 세로 rows칸 격자의 삼각형이다. 정점은 first부터 가로 줄 차례다.
template <class SectionOf>
void AddGrid(TestMesh& mesh, uint32 first, uint32 rows, uint32 columns, SectionOf&& sectionOf) {
    const uint32 stride = columns + 1;
    for (uint32 row = 0; row < rows; ++row) {
        for (uint32 column = 0; column < columns; ++column) {
            const uint32 at = first + row * stride + column;
            const uint32 section = sectionOf(row, column);
            AddTriangle(mesh, at, at + stride, at + 1, section);
            AddTriangle(mesh, at + 1, at + stride, at + stride + 1, section);
        }
    }
}

// firstIndex부터의 삼각형을 뒤집는다. 앞면은 UE처럼 (c − a) × (b − a) 쪽이다.
void FlipTriangles(TestMesh& mesh, usize firstIndex) {
    for (usize index = firstIndex; index < mesh.indices.Size(); index += 3) {
        const uint32 kept = mesh.indices[index + 1];
        mesh.indices[index + 1] = mesh.indices[index + 2];
        mesh.indices[index + 2] = kept;
    }
}

float Angle(uint32 index, uint32 count) {
    // 끝 정점이 첫 정점과 bit까지 같은 자리에 놓인다.
    return static_cast<float>(index % count) / static_cast<float>(count) * 2.0f * math::Pi<float>;
}

double Distance(const Vec3& a, const Vec3& b) noexcept {
    return (Vec3d(a) - Vec3d(b)).Length();
}

bool Contains(const PolyteSphere& outer, const PolyteSphere& inner) noexcept {
    return Distance(outer.center, inner.center) + static_cast<double>(inner.radius) <=
           static_cast<double>(outer.radius);
}

// 삼각형 cluster 하나가 늘 지켜야 하는 것이다.
void CheckTriangleCluster(const PolyteClusterSet& set, const PolyteCluster& cluster) {
    CHECK(cluster.triangleCount > 0 && cluster.triangleCount <= PolyteClusterMaxTriangles);
    CHECK(cluster.vertexCount >= 3 && cluster.vertexCount <= PolyteClusterMaxVertices);
    CHECK(set.Bricks(cluster).IsEmpty() && set.VoxelShapes(cluster).IsEmpty());
    uint16 last = 0;
    for (const uint16 section : set.TriangleSections(cluster)) {
        CHECK(section >= last);
        last = section;
    }

    for (const uint8 vertex : set.Triangles(cluster)) {
        CHECK(vertex < cluster.vertexCount);
    }

    for (const Vec3& position : set.Positions(cluster)) {
        CHECK(Distance(position, cluster.sphere.center) <=
              static_cast<double>(cluster.sphere.radius));
    }
}

// voxel cluster 하나가 늘 지켜야 하는 것이다. 정점은 brick 차례, 칸 번호 차례로 놓인 voxel이다.
void CheckVoxelCluster(const PolyteClusterSet& set, const PolyteCluster& cluster) {
    CHECK(cluster.brickCount <= PolyteClusterMaxBricks);
    CHECK(cluster.vertexCount > 0 && cluster.vertexCount <= PolyteClusterMaxVoxels);
    CHECK(cluster.triangleCount == 0 && cluster.surfaceArea == 0.0f);
    CHECK(cluster.voxelSize > 0.0f && cluster.level > 0);
    REQUIRE(set.VoxelShapes(cluster).Size() == cluster.vertexCount);
    const auto size = static_cast<double>(cluster.voxelSize);
    const Span<const Vec3> positions = set.Positions(cluster);
    uint32 voxel = 0;
    uint16 last = 0;
    for (const PolyteBrick& brick : set.Bricks(cluster)) {
        CHECK(brick.mask != 0 && brick.section >= last);
        CHECK(brick.firstVoxel == voxel);
        last = brick.section;
        for (uint32 cell = 0; cell < 64; ++cell) {
            if ((brick.mask >> cell & 1) == 0) {
                continue;
            }

            REQUIRE(voxel < cluster.vertexCount);
            const Vec3d low = Vec3d(brick.x + static_cast<int32>(cell % 4),
                                    brick.y + static_cast<int32>(cell / 4 % 4),
                                    brick.z + static_cast<int32>(cell / 16)) *
                              size;
            CHECK(positions[voxel] == Vec3(low + Vec3d(0.5, 0.5, 0.5) * size));
            for (uint32 corner = 0; corner < 8; ++corner) {
                const Vec3d step((corner & 1) != 0 ? size : 0.0, (corner & 2) != 0 ? size : 0.0,
                                 (corner & 4) != 0 ? size : 0.0);
                const Vec3 place(low + step);
                CHECK(Distance(place, cluster.sphere.center) <=
                      static_cast<double>(cluster.sphere.radius) * 1.000001);
                const float slack = cluster.voxelSize * 0.001f;
                CHECK(place.x >= cluster.boxMin.x - slack && place.x <= cluster.boxMax.x + slack);
                CHECK(place.y >= cluster.boxMin.y - slack && place.y <= cluster.boxMax.y + slack);
                CHECK(place.z >= cluster.boxMin.z - slack && place.z <= cluster.boxMax.z + slack);
            }

            ++voxel;
        }
    }

    CHECK(voxel == cluster.vertexCount);
    const uint32 stride = set.format.Stride();
    const Span<const float> attributes = set.Attributes(cluster);
    for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
        const float* normal = &attributes[usize{vertex} * stride + PolyteVertexFormat::NormalAt];
        const float length = Vec3(normal[0], normal[1], normal[2]).Length();
        CHECK(length > 0.999f && length < 1.001f);
    }
}

} // namespace

void TestSkin::Fill(const TestMesh& mesh, uint32 influenceCount, uint32 bonesInMesh) {
    influences = influenceCount;
    boneCount = bonesInMesh;
    const auto highest = static_cast<float>(boneCount - 1);
    const uint32 lastFirst = boneCount > influences ? boneCount - influences : 0u;
    for (const Vec3& position : mesh.positions) {
        const float along =
            math::Min(math::Max((position.z + 100.0f) / 200.0f * highest, 0.0f), highest);
        const uint32 first = math::Min(static_cast<uint32>(along), lastFirst);
        const float share = 0.3f + 0.4f * (along - math::Floor(along));
        uint32 left = 65535;
        for (uint32 index = 0; index < influences; ++index) {
            const bool last = index + 1 == influences || first + index + 1 >= boneCount;
            const uint32 weight =
                last ? left : static_cast<uint32>(static_cast<float>(left) * share);
            CHECK(bones.TryPushBack(static_cast<uint16>(math::Min(first + index, boneCount - 1))));
            CHECK(weights.TryPushBack(static_cast<uint16>(weight)));
            left -= weight;
        }
    }
}

PolyteDagInput TestSkin::InputOf(const TestMesh& mesh) const noexcept {
    PolyteDagInput input = mesh.Input();
    input.vertices.influencesPerVertex = influences;
    input.vertices.boneCount = boneCount;
    input.vertices.bones = bones.View();
    input.vertices.boneWeights = weights.View();
    return input;
}

PolyteDagInput TestMesh::Input() const noexcept {
    PolyteDagInput input;
    input.vertices.positions = positions.View();
    input.vertices.normals = normals.View();
    input.vertices.texCoordChannels = texCoords.IsEmpty() ? 0 : 1;
    input.vertices.texCoords = texCoords.View();
    input.vertices.colors = colors.View();
    input.indices = indices.View();
    input.triangleSections = sections.View();
    return input;
}

void MakeSphere(TestMesh& mesh, uint32 rings, uint32 slices, uint32 sectionCount) {
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float v = static_cast<float>(ring) / static_cast<float>(rings);
        const bool pole = ring == 0 || ring == rings;
        const float polar = v * math::Pi<float>;
        const float height = pole ? (ring == 0 ? 1.0f : -1.0f) : math::Cos(polar);
        const float width = pole ? 0.0f : math::Sin(polar);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            const float angle = Angle(slice, slices);
            const Vec3 normal(math::Cos(angle) * width, math::Sin(angle) * width, height);
            AddVertex(mesh, normal * SphereRadius, normal,
                      Vec2(static_cast<float>(slice) / static_cast<float>(slices), v));
        }
    }

    AddGrid(mesh, 0, rings, slices,
            [&](uint32, uint32 column) noexcept { return column * sectionCount / slices; });
    FlipTriangles(mesh, 0);
}

void MakeTorus(TestMesh& mesh, uint32 rings, uint32 slices) {
    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float around = Angle(ring, rings);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            const float tube = Angle(slice, slices);
            const Vec3 normal(math::Cos(around) * math::Cos(tube),
                              math::Sin(around) * math::Cos(tube), math::Sin(tube));
            const float reach = TorusMajor + TorusMinor * math::Cos(tube);
            AddVertex(mesh,
                      Vec3(math::Cos(around) * reach, math::Sin(around) * reach,
                           math::Sin(tube) * TorusMinor),
                      normal,
                      Vec2(static_cast<float>(ring) / static_cast<float>(rings) * 4.0f,
                           static_cast<float>(slice) / static_cast<float>(slices)));
        }
    }

    AddGrid(mesh, 0, rings, slices, [](uint32, uint32) noexcept { return 0u; });
    FlipTriangles(mesh, 0);
}

void MakeSectionBox(TestMesh& mesh, uint32 cells) {
    for (uint32 face = 0; face < 6; ++face) {
        const uint32 axis = face / 2;
        const float side = face % 2 == 0 ? 1.0f : -1.0f;
        const auto first = static_cast<uint32>(mesh.positions.Size());
        for (uint32 row = 0; row <= cells; ++row) {
            for (uint32 column = 0; column <= cells; ++column) {
                const float u = static_cast<float>(column) / static_cast<float>(cells);
                const float v = static_cast<float>(row) / static_cast<float>(cells);
                float position[3] = {};
                float normal[3] = {};
                position[axis] = side * BoxHalf;
                position[(axis + 1) % 3] = (u * 2.0f - 1.0f) * BoxHalf;
                position[(axis + 2) % 3] = (v * 2.0f - 1.0f) * BoxHalf;
                normal[axis] = side;
                AddVertex(mesh, Vec3(position[0], position[1], position[2]),
                          Vec3(normal[0], normal[1], normal[2]), Vec2(u, v));
            }
        }

        const auto firstIndex = mesh.indices.Size();
        AddGrid(mesh, first, cells, cells, [face](uint32, uint32) noexcept { return face; });
        // 두 방향의 면이 모두 바깥을 보게 한다.
        if (side < 0.0f) {
            FlipTriangles(mesh, firstIndex);
        }
    }
}

void MakeTerrain(TestMesh& mesh, uint32 cells, float size, float height) {
    const float step = size / static_cast<float>(cells);
    const auto heightAt = [&](float x, float y) noexcept {
        return height * (math::Sin(x * 0.013f) * math::Cos(y * 0.017f) +
                         0.3f * math::Sin(x * 0.071f + y * 0.053f));
    };
    for (uint32 row = 0; row <= cells; ++row) {
        for (uint32 column = 0; column <= cells; ++column) {
            const float x = static_cast<float>(column) * step;
            const float y = static_cast<float>(row) * step;
            const Vec3 slope(heightAt(x - step, y) - heightAt(x + step, y),
                             heightAt(x, y - step) - heightAt(x, y + step), 2.0f * step);
            AddVertex(mesh, Vec3(x, y, heightAt(x, y)), slope / slope.Length(),
                      Vec2(x / size, y / size));
        }
    }

    AddGrid(mesh, 0, cells, cells, [](uint32, uint32) noexcept { return 0u; });
}

void MakeCards(TestMesh& mesh, uint32 count) {
    for (uint32 card = 0; card < count; ++card) {
        const float angle = static_cast<float>(card) * 2.4f;
        const float reach = 6.0f * math::Sqrt(static_cast<float>(card) + 0.5f);
        const Vec3 center(math::Cos(angle) * reach, math::Sin(angle) * reach,
                          static_cast<float>(card % 7) * 4.0f);
        const Vec3 right(math::Cos(angle * 3.0f) * 3.0f, math::Sin(angle * 3.0f) * 3.0f, 0.0f);
        const Vec3 up(0.0f, 0.0f, 3.0f);
        const Vec3 normal = Cross(right, up) / 9.0f;
        const auto first = static_cast<uint32>(mesh.positions.Size());
        AddVertex(mesh, center - right - up, normal, Vec2(0.0f, 0.0f));
        AddVertex(mesh, center + right - up, normal, Vec2(1.0f, 0.0f));
        AddVertex(mesh, center - right + up, normal, Vec2(0.0f, 1.0f));
        AddVertex(mesh, center + right + up, normal, Vec2(1.0f, 1.0f));
        AddTriangle(mesh, first, first + 2, first + 1, 0);
        AddTriangle(mesh, first + 2, first + 3, first + 1, 0);
    }
}

void MakeSimilarCards(TestMesh& mesh, uint32 count, float growth) {
    constexpr uint32 Columns = 64;
    constexpr float Spacing = 40.0f;
    for (uint32 card = 0; card < count; ++card) {
        const float size = 5.0f + growth * static_cast<float>(card % 97);
        const Vec3 corner(static_cast<float>(card % Columns) * Spacing,
                          static_cast<float>(card / Columns) * Spacing,
                          static_cast<float>(card * 37 % 100));
        const auto first = static_cast<uint32>(mesh.positions.Size());
        for (uint32 index = 0; index < 4; ++index) {
            const Vec2 uv(static_cast<float>(index & 1), static_cast<float>(index >> 1));
            AddVertex(mesh, corner + Vec3(uv.x * size, uv.y * size, 0.0f), Vec3(0.0f, 0.0f, 1.0f),
                      uv);
        }

        AddTriangle(mesh, first, first + 1, first + 2, 0);
        AddTriangle(mesh, first + 2, first + 1, first + 3, 0);
    }
}

void CheckShape(const PolyteFallbackMesh& mesh) {
    CHECK(mesh.attributes.Size() == mesh.positions.Size() * mesh.format.AttributeCount());
    uint32 next = 0;
    for (usize index = 0; index < mesh.sections.Size(); ++index) {
        const PolyteFallbackSection& section = mesh.sections[index];
        CHECK(section.firstIndex == next);
        CHECK(section.triangleCount > 0);
        CHECK(index == 0 || section.section > mesh.sections[index - 1].section);
        next += section.triangleCount * 3;
    }

    CHECK(next == mesh.indices.Size());
    for (const uint32 index : mesh.indices) {
        CHECK(index < mesh.positions.Size());
    }
}

usize OpenEdges(const PolyteFallbackMesh& mesh, Allocator& allocator) {
    Array<uint32> places(allocator);
    CHECK(places.TryResize(mesh.positions.Size()));
    CHECK(FindSharedPositions(mesh.positions.View(), places.View()));
    Array<uint64> edges(allocator);
    for (usize first = 0; first < mesh.indices.Size(); first += 3) {
        for (usize corner = 0; corner < 3; ++corner) {
            const uint32 from = places[mesh.indices[first + corner]];
            const uint32 to = places[mesh.indices[first + (corner + 1) % 3]];
            // 같은 두 점을 잇는 모서리는 방향을 버리고 끝 bit에 적는다.
            const uint64 low = math::Min(from, to);
            const uint64 high = math::Max(from, to);
            CHECK(edges.TryPushBack(low << 33 | high << 1 | (from < to ? 1 : 0)));
        }
    }

    algo::Sort(edges.View());
    usize open = 0;
    for (usize begin = 0; begin < edges.Size();) {
        usize end = begin;
        int32 balance = 0;
        for (; end < edges.Size() && edges[end] >> 1 == edges[begin] >> 1; ++end) {
            balance += (edges[end] & 1) != 0 ? 1 : -1;
        }

        open += balance != 0 ? 1 : 0;
        begin = end;
    }

    return open;
}

void MakeLeaves(TestMesh& mesh, uint32 count, float radius, float size) {
    RandomStream random(count);
    const auto direction = [&random]() noexcept {
        const float z = random.NextFloatInRange(-1.0f, 1.0f);
        const float angle = random.NextFloatInRange(0.0f, 2.0f * math::Pi<float>);
        const float side = math::Sqrt(math::Max(1.0f - z * z, 0.0f));
        return Vec3(side * math::Cos(angle), side * math::Sin(angle), z);
    };
    for (uint32 leaf = 0; leaf < count; ++leaf) {
        // 고른 값 셋 가운데 큰 것은 공 안에 고르게 흩어진 점의 반지름과 분포가 같다.
        const float reach =
            radius *
            math::Max(math::Max(random.NextFloat01(), random.NextFloat01()), random.NextFloat01());
        const Vec3 center = direction() * reach;
        const Vec3 normal = direction();
        const Vec3 helper = math::Abs(normal.z) < 0.9f ? Vec3::UnitZ() : Vec3::UnitX();
        const Vec3 side = Cross(helper, normal);
        const Vec3 right = side / side.Length() * (size * 0.5f);
        const Vec3 up = Cross(normal, right);
        const auto first = static_cast<uint32>(mesh.positions.Size());
        const uint32 section = center.z > 0.0f ? 1 : 0;
        AddVertex(mesh, center - right - up, normal, Vec2(0.0f, 0.0f));
        AddVertex(mesh, center + right - up, normal, Vec2(1.0f, 0.0f));
        AddVertex(mesh, center - right + up, normal, Vec2(0.0f, 1.0f));
        AddVertex(mesh, center + right + up, normal, Vec2(1.0f, 1.0f));
        AddTriangle(mesh, first, first + 2, first + 1, section);
        AddTriangle(mesh, first + 2, first + 3, first + 1, section);
    }
}

namespace {

// 묶음 하나가 붙임을 감싸고 오차가 줄지 않는지, 수가 상한 안인지 본다.
void CheckGroup(const PolyteDag& dag, const PolyteClusterGroup& group) {
    const Span<const uint32> attachments = dag.Attachments(group);
    uint32 clusters = group.childCount;
    for (const uint32 number : attachments) {
        REQUIRE(number < dag.attachments.Size());
        const PolyteAttachment& attachment = dag.attachments[number];
        const PolyteAssemblyPart& part = dag.parts[attachment.part];
        const polyte_build::Placement placement(attachment.transform);
        clusters += part.rootClusters;
        for (uint32 index = 0; index < part.clusterCount; ++index) {
            const PolyteCluster& cluster = dag.set.clusters[part.firstCluster + index];
            if (dag.groups[cluster.group].root) {
                CHECK(group.parentLodError >= placement.Length(cluster.lodError));
                CHECK(group.level >= cluster.level);
                CHECK(Contains(group.lodSphere, placement.Sphere(cluster.lodSphere)));
                CHECK(Contains(group.sphere, placement.Sphere(cluster.sphere)));
            }
        }
    }

    CHECK(group.childCount + group.attachmentCount > 0);
    CHECK(group.childCount + group.attachmentCount <= PolyteGroupMaxClusters);
    CHECK(group.root || clusters <= PolyteGroupMaxClusters);
    CHECK(group.root == (group.parentCount == 0));
    CHECK(!group.root || group.parentLodError == PolyteRootError);
    // 마지막 voxel cluster 하나는 더 작은 cluster 하나로 줄 수 있다.
    const bool shrunk =
        clusters == 1 && group.parentCount == 1 && dag.set.clusters[group.firstParent].IsVoxels() &&
        (group.childCount == 0 || dag.set.clusters[group.firstParent].brickCount <
                                      dag.set.clusters[dag.Children(group)[0]].brickCount);
    CHECK(group.root || group.parentCount < clusters || shrunk);
}

// [firstCluster, lastCluster)와 [firstGroup, lastGroup)이 저희끼리만 이어진 계층인지 보고 잎의
// 삼각형 수를 돌려준다.
uint32 CheckRange(const PolyteDag& dag, uint32 firstCluster, uint32 lastCluster, uint32 firstGroup,
                  uint32 lastGroup, bool trimmed) {
    uint32 leafTriangles = 0;
    for (uint32 index = firstCluster; index < lastCluster; ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        if (cluster.IsVoxels()) {
            CheckVoxelCluster(dag.set, cluster);
        } else {
            CheckTriangleCluster(dag.set, cluster);
        }

        if (!(cluster.group >= firstGroup && cluster.group < lastGroup)) {
            CHECK(!"the group is outside its hierarchy");
            return leafTriangles;
        }

        const PolyteClusterGroup& group = dag.groups[cluster.group];
        CHECK(group.parentLodError >= cluster.lodError);
        CHECK(Contains(group.lodSphere, cluster.lodSphere));
        CHECK(Contains(group.sphere, cluster.sphere));
        bool listed = false;
        for (const uint32 child : dag.Children(group)) {
            listed = listed || child == index;
        }

        CHECK(listed);
        if (cluster.generatingGroup == PolyteNoGroup) {
            CHECK(trimmed || (cluster.level == 0 && cluster.lodError == 0.0f));
            leafTriangles += cluster.triangleCount;
            continue;
        }

        const PolyteClusterGroup& source = dag.groups[cluster.generatingGroup];
        CHECK(cluster.generatingGroup >= firstGroup && cluster.generatingGroup < cluster.group);
        CHECK(cluster.level == source.level + 1);
        CHECK(cluster.lodError == source.parentLodError);
        CHECK(cluster.lodSphere.radius == source.lodSphere.radius);
        CHECK(cluster.lodSphere.center == source.lodSphere.center);
        CHECK(index >= source.firstParent && index < source.firstParent + source.parentCount);
        for (const uint32 child : dag.Children(source)) {
            CHECK(cluster.IsVoxels() || !dag.set.clusters[child].IsVoxels());
        }
    }

    bool rootsStarted = false;
    for (uint32 number = firstGroup; number < lastGroup; ++number) {
        CheckGroup(dag, dag.groups[number]);
        CHECK(!rootsStarted || dag.groups[number].root);
        rootsStarted = dag.groups[number].root;
    }

    return leafTriangles;
}

} // namespace

namespace {

// 부품의 뿌리 가운데 가장 큰 오차다.
float RootError(const PolyteDag& dag, const PolyteAssemblyPart& part) {
    float error = 0.0f;
    for (uint32 index = 0; index < part.clusterCount; ++index) {
        const PolyteCluster& cluster = dag.set.clusters[part.firstCluster + index];
        if (dag.groups[cluster.group].root) {
            error = math::Max(error, cluster.lodError);
        }
    }

    return error;
}

} // namespace

void CheckHierarchy(const PolyteDag& dag, bool trimmed) {
    uint32 firstCluster = 0;
    uint32 firstGroup = 0;
    for (const PolyteAssemblyPart& part : dag.parts) {
        CHECK(part.firstCluster == firstCluster && part.firstGroup == firstGroup);
        CHECK(part.clusterCount > 0 && part.groupCount > 0);
        firstCluster += part.clusterCount;
        firstGroup += part.groupCount;
        CHECK(CheckRange(dag, part.firstCluster, firstCluster, part.firstGroup, firstGroup,
                         trimmed) == part.leafTriangles);
        uint32 roots = 0;
        for (uint32 number = part.firstGroup; number < firstGroup; ++number) {
            CHECK(dag.groups[number].attachmentCount == 0);
            roots += dag.groups[number].root ? dag.groups[number].childCount : 0;
        }

        CHECK(roots == part.rootClusters);
        // 합칠 수 있는 부품의 뿌리는 한 묶음이다.
        CHECK(roots > PolyteGroupMaxClusters / 2 || firstGroup == part.firstGroup + 1 ||
              !dag.groups[firstGroup - 2].root);
    }

    CHECK(dag.FirstMeshGroup() == firstGroup);
    uint64 leafTriangles =
        CheckRange(dag, firstCluster, static_cast<uint32>(dag.set.clusters.Size()), firstGroup,
                   static_cast<uint32>(dag.groups.Size()), trimmed);
    uint32 roots = 0;
    usize listed = 0;
    for (uint32 number = firstGroup; number < dag.groups.Size(); ++number) {
        const PolyteClusterGroup& group = dag.groups[number];
        roots += group.root ? group.childCount : 0;
        for (const uint32 attachment : dag.Attachments(group)) {
            CHECK(dag.attachments[attachment].group == number);
            roots += group.root ? dag.parts[dag.attachments[attachment].part].rootClusters : 0;
            ++listed;
        }
    }

    // 붙임마다 묶음이 하나이고 그 묶음이 붙임을 가지므로, 수가 같으면 저마다 한 번만 나온 것이다.
    CHECK(listed == dag.attachments.Size());
    for (usize index = 0; index < dag.parts.Size(); ++index) {
        uint32 attached = 0;
        uint32 unmerged = 0;
        for (const PolyteAttachment& attachment : dag.attachments) {
            if (attachment.part == index) {
                ++attached;
                unmerged += dag.groups[attachment.group].root ? 1 : 0;
            }
        }

        CHECK(attached > 0 && unmerged == dag.parts[index].unmergedAttachments);
        leafTriangles += static_cast<uint64>(attached) * dag.parts[index].leafTriangles;
    }

    for (const PolyteAttachment& attachment : dag.attachments) {
        CHECK(attachment.stretch == PolyteAttachmentStretch(attachment.transform));
    }

    // 자식의 오차보다 작은 voxel은 새 모양을 담지 못하고 자리만 차지한다. 붙임의 오차는 늘린 뒤의
    // 값이다.
    for (const PolyteClusterGroup& group : dag.groups) {
        for (uint32 index = 0; index < group.parentCount; ++index) {
            const PolyteCluster& parent = dag.set.clusters[group.firstParent + index];
            if (!parent.IsVoxels()) {
                continue;
            }

            float childError = 0.0f;
            for (const uint32 child : dag.Children(group)) {
                childError = math::Max(childError, dag.set.clusters[child].lodError);
            }

            for (const uint32 number : dag.Attachments(group)) {
                const PolyteAttachment& attachment = dag.attachments[number];
                childError = math::Max(childError, RootError(dag, dag.parts[attachment.part]) *
                                                       attachment.stretch);
            }

            CHECK(parent.voxelSize >= childError * 0.999f);
        }
    }

    CHECK(leafTriangles == dag.leafTriangles);
    CHECK(roots == dag.rootClusters);
}

namespace {

// 한 cluster에서 루트까지 가는 길들에 있는, 고른 cluster의 수 가운데 가장 적은 것과 많은 것이다.
struct PathCount {
    uint32 fewest = 0;
    uint32 most = 0;
};

// 부모들 가운데 하나를 지나는 길 전체다. 부모가 없으면 above다.
PathCount ThroughParents(const PolyteClusterGroup& group, Span<const PathCount> counts,
                         const PathCount& above) {
    if (group.parentCount == 0) {
        return above;
    }

    PathCount merged = counts[group.firstParent];
    for (uint32 index = 1; index < group.parentCount; ++index) {
        const PathCount& other = counts[group.firstParent + index];
        merged.fewest = math::Min(merged.fewest, other.fewest);
        merged.most = math::Max(merged.most, other.most);
    }

    return merged;
}

} // namespace

void CheckCovers(const PolyteDag& dag, const PolyteCut& cut, Allocator& allocator) {
    REQUIRE(cut.attachments.Size() == cut.clusters.Size());
    Array<PathCount> counts(allocator);
    Array<uint8> chosen(allocator);
    REQUIRE(counts.TryResize(dag.set.clusters.Size()) && chosen.TryResize(dag.set.clusters.Size()));
    usize at = 0;
    uint64 triangles = 0;
    // 부모의 번호가 자식보다 크므로 뒤에서부터 보면 부모가 늘 먼저다.
    const auto check = [&](uint32 first, uint32 last, uint32 attachment, const PathCount& above) {
        for (uint32 index = first; index < last; ++index) {
            chosen[index] = 0;
        }

        uint32 previous = 0;
        const usize start = at;
        for (; at < cut.clusters.Size() && cut.attachments[at] == attachment; ++at) {
            const uint32 cluster = cut.clusters[at];
            CHECK(cluster >= first && cluster < last && (at == start || cluster > previous));
            previous = cluster;
            chosen[cluster] = 1;
            triangles += dag.set.clusters[cluster].triangleCount;
        }

        for (uint32 index = last; index-- != first;) {
            const PolyteCluster& cluster = dag.set.clusters[index];
            PathCount count = ThroughParents(dag.groups[cluster.group], counts.View(), above);
            count.fewest += chosen[index];
            count.most += chosen[index];
            counts[index] = count;
            if (cluster.generatingGroup == PolyteNoGroup) {
                CHECK(count.fewest == 1 && count.most == 1);
            }
        }
    };
    const uint32 meshFirst =
        dag.parts.IsEmpty() ? 0 : dag.parts.Last().firstCluster + dag.parts.Last().clusterCount;
    check(meshFirst, static_cast<uint32>(dag.set.clusters.Size()), PolyteNoAttachment, {});
    for (uint32 number = 0; number < dag.attachments.Size(); ++number) {
        const PolyteAttachment& attachment = dag.attachments[number];
        const PolyteAssemblyPart& part = dag.parts[attachment.part];
        const PathCount above =
            ThroughParents(dag.groups[attachment.group], counts.View(), PathCount{});
        check(part.firstCluster, part.firstCluster + part.clusterCount, number, above);
    }

    CHECK(at == cut.clusters.Size());
    CHECK(triangles == cut.triangleCount);
}

} // namespace rocks::polyte_test
