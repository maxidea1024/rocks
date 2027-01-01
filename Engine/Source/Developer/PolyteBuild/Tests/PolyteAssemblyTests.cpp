#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteFallback.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/PolytePlacement.h"
#include "PolyteAssemblyTestData.h"
#include "PolyteTestMeshes.h"

// 부품을 여러 번 놓은 메시의 계층 시험이다(Docs/Design/Polyte 11.9절).
using namespace rocks;
using namespace rocks::polyte_test;

namespace polyte_assembly_tests_file {
namespace {

using polyte_build::Placement;

template <class T>
bool Same(const Array<T>& a, const Array<T>& b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size() * sizeof(T));
}

bool SameAssembly(const PolyteDag& a, const PolyteDag& b) noexcept {
    bool same =
        Same(a.set.clusters, b.set.clusters) && Same(a.set.positions, b.set.positions) &&
        Same(a.set.attributes, b.set.attributes) && Same(a.set.triangles, b.set.triangles) &&
        Same(a.set.triangleSections, b.set.triangleSections) &&
        Same(a.set.voxelShapes, b.set.voxelShapes) && Same(a.groupClusters, b.groupClusters) &&
        Same(a.parts, b.parts) && Same(a.groupAttachments, b.groupAttachments) &&
        a.set.bricks.Size() == b.set.bricks.Size() &&
        a.attachments.Size() == b.attachments.Size() && a.groups.Size() == b.groups.Size() &&
        a.rootClusters == b.rootClusters && a.leafTriangles == b.leafTriangles &&
        a.surfaceArea == b.surfaceArea;
    for (usize index = 0; same && index < a.set.bricks.Size(); ++index) {
        same = a.set.bricks[index].mask == b.set.bricks[index].mask &&
               a.set.bricks[index].bone == b.set.bricks[index].bone;
    }

    for (usize index = 0; same && index < a.attachments.Size(); ++index) {
        same = a.attachments[index].group == b.attachments[index].group &&
               a.attachments[index].part == b.attachments[index].part;
    }

    return same;
}

// 눈 자리와 허용 오차를 바꿔 가며 고른 절단면을 visit에 넘긴다.
template <class Visit>
void ForViews(const PolyteDag& dag, Allocator& allocator, Visit&& visit) {
    constexpr double Distances[] = {150.0, 700.0, 4000.0, 60000.0};
    constexpr double Errors[] = {0.2, 1.0, 6.0};
    for (const double distance : Distances) {
        for (const double error : Errors) {
            PolyteCutView view;
            view.eye = Vec3d(distance, distance * 0.3, -distance * 0.2);
            view.pixelsPerUnit = 1000.0;
            view.maxPixelError = error;
            PolyteCut cut(allocator);
            REQUIRE(SelectPolyteCut(dag, view, cut));
            visit(view, cut);
        }
    }
}

uint32 VoxelClusters(const PolyteDag& dag, uint32 first) noexcept {
    uint32 count = 0;
    for (uint32 index = first; index < dag.set.clusters.Size(); ++index) {
        count += dag.set.clusters[index].IsVoxels() ? 1 : 0;
    }

    return count;
}

uint32 FirstMeshCluster(const PolyteDag& dag) noexcept {
    return dag.parts.IsEmpty() ? 0 : dag.parts.Last().firstCluster + dag.parts.Last().clusterCount;
}

// 놓인 삼각형 하나다. 가장 작은 꼭짓점이 앞에 오게 돌려 놓는다(도는 방향은 그대로다).
struct PlacedTriangle {
    Vec3 corners[3];

    static bool Less(const Vec3& a, const Vec3& b) noexcept {
        return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
    }

    static PlacedTriangle Of(const Vec3& a, const Vec3& b, const Vec3& c) noexcept {
        if (Less(b, a) && !Less(c, b)) {
            return PlacedTriangle{{b, c, a}};
        }

        return Less(c, a) && Less(c, b) ? PlacedTriangle{{c, a, b}} : PlacedTriangle{{a, b, c}};
    }

    bool operator<(const PlacedTriangle& other) const noexcept {
        for (uint32 corner = 0; corner < 3; ++corner) {
            if (!(corners[corner] == other.corners[corner])) {
                return Less(corners[corner], other.corners[corner]);
            }
        }

        return false;
    }
};

void AddMesh(const TestMesh& mesh, const Placement* placement, Array<PlacedTriangle>& out) {
    const auto place = [&](uint32 index) noexcept {
        const Vec3& position = mesh.positions[mesh.indices[index]];
        return placement != nullptr ? Vec3(placement->Point(Vec3d(position))) : position;
    };
    const uint32 second = placement != nullptr && placement->IsMirrored() ? 2 : 1;
    for (uint32 first = 0; first < mesh.indices.Size(); first += 3) {
        const Vec3 a = place(first);
        const Vec3 b = place(first + second);
        const Vec3 c = place(first + 3 - second);
        if (!(a == b) && !(b == c) && !(c == a)) {
            CHECK(out.TryPushBack(PlacedTriangle::Of(a, b, c)));
        }
    }
}

} // namespace

TEST(PolyteAssembly_HoldsEveryAttachmentOnce) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(60, PlacementShape::Any);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    CheckHierarchy(dag);
    // 삼각형 둘짜리 카드는 바탕 메시에 들었다.
    REQUIRE(dag.parts.Size() == 2 && dag.attachments.Size() == 120);
    CHECK(dag.parts[0].source == 0 && dag.parts[1].source == 1);
    CHECK(dag.parts[1].leafTriangles == 600);
    for (usize index = 0; index < dag.attachments.Size(); ++index) {
        CHECK(dag.attachments[index].part == index % 2);
    }

    CHECK(dag.rootClusters == 1);
    CHECK(dag.parts[0].unmergedAttachments == 0 && dag.parts[1].unmergedAttachments == 0);
    ForViews(dag, allocator,
             [&](const PolyteCutView&, const PolyteCut& cut) { CheckCovers(dag, cut, allocator); });
    constexpr uint32 Triangles[] = {100, 5000, 30000, 100000};
    for (const uint32 triangles : Triangles) {
        PolyteCutTarget target;
        target.triangles = triangles;
        PolyteCut cut(allocator);
        REQUIRE(FindPolyteCut(dag, target, cut));
        CheckCovers(dag, cut, allocator);
        CHECK(cut.triangleCount > triangles || cut.triangleCount == dag.leafTriangles);
    }

    // 아주 멀면 메시 전체가 cluster 하나다.
    PolyteCutView far;
    far.eye = Vec3d(1.0e7, 0.0, 0.0);
    PolyteCut cut(allocator);
    REQUIRE(SelectPolyteCut(dag, far, cut));
    CHECK(cut.clusters.Size() == 1 && cut.attachments[0] == PolyteNoAttachment);
}

TEST(PolyteAssembly_LeavesMatchThePlacedParts) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(12, PlacementShape::Any, 9);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    Array<PlacedTriangle> wanted(allocator);
    AddMesh(tree.trunk, nullptr, wanted);
    const TestMesh* const meshes[] = {&tree.branch, &tree.leaves, &tree.card};
    double low = 0.0;
    double high = 0.0;
    for (const PolyteAttachment& attachment : tree.attachments) {
        const Placement placement(attachment.transform);
        AddMesh(*meshes[attachment.part], &placement, wanted);
    }

    for (const PlacedTriangle& triangle : wanted) {
        for (const Vec3& corner : triangle.corners) {
            low = math::Min(low, static_cast<double>(corner.x));
            high = math::Max(high, static_cast<double>(corner.x));
        }
    }

    // 상자는 놓인 모든 삼각형을 감싼다. 부품 상자를 돌린 것이라 조금 클 수 있다.
    CHECK(static_cast<double>(dag.boxMin.x) <= low && static_cast<double>(dag.boxMax.x) >= high);
    CHECK(static_cast<double>(dag.boxMax.x - dag.boxMin.x) < (high - low) * 1.5);
    PolyteCut cut(allocator);
    REQUIRE(FindPolyteCut(dag, {}, cut));
    CHECK(cut.triangleCount == dag.leafTriangles && cut.error == 0.0f);
    Array<PlacedTriangle> found(allocator);
    for (usize index = 0; index < cut.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[cut.clusters[index]];
        const uint32 number = cut.attachments[index];
        const Placement placement(number == PolyteNoAttachment ? PolyteAttachmentTransform{}
                                                               : dag.attachments[number].transform);
        const Span<const Vec3> positions = dag.set.Positions(cluster);
        const Span<const uint8> corners = dag.set.Triangles(cluster);
        const auto place = [&](uint8 vertex) noexcept {
            return number == PolyteNoAttachment ? positions[vertex]
                                                : Vec3(placement.Point(Vec3d(positions[vertex])));
        };
        const usize second = placement.IsMirrored() ? 2 : 1;
        for (usize first = 0; first < corners.Size(); first += 3) {
            CHECK(found.TryPushBack(PlacedTriangle::Of(place(corners[first]),
                                                       place(corners[first + second]),
                                                       place(corners[first + 3 - second]))));
        }
    }

    REQUIRE(found.Size() == wanted.Size());
    algo::Sort(found.View());
    algo::Sort(wanted.View());
    uint32 different = 0;
    for (usize index = 0; index < found.Size(); ++index) {
        different += found[index] < wanted[index] || wanted[index] < found[index] ? 1 : 0;
    }

    CHECK(different == 0);
}

// 거울로 뒤집고 기울여 놓은 구를 합친 cluster도 법선이 바깥을 보고 삼각형이 그 쪽을 향한다.
TEST(PolyteAssembly_MergedSurfacesFaceOutward) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 24, 48);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(3);
    constexpr uint32 Side = 8;
    constexpr float Step = 1000.0f;
    for (uint32 index = 0; index < Side * Side; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 0.0f, PlacementShape::Any);
        attachment.transform.origin = Vec3(static_cast<float>(index % Side) * Step,
                                           static_cast<float>(index / Side) * Step, 0.0f);
        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    uint32 checked = 0;
    uint32 wrongFaces = 0;
    uint32 wrongNormals = 0;
    for (uint32 index = FirstMeshCluster(dag); index < dag.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        if (cluster.lodError > 30.0f) {
            continue;
        }

        const Span<const Vec3> positions = dag.set.Positions(cluster);
        const Span<const float> attributes = dag.set.Attributes(cluster);
        const usize stride = dag.set.format.Stride();
        const Span<const uint8> corners = dag.set.Triangles(cluster);
        for (usize first = 0; first < corners.Size(); first += 3) {
            const Vec3d a(positions[corners[first]]);
            const Vec3d b(positions[corners[first + 1]]);
            const Vec3d c(positions[corners[first + 2]]);
            const Vec3d face = Cross(c - a, b - a);
            const float* values = &attributes[corners[first] * stride];
            const Vec3d normal(values[0], values[1], values[2]);
            const auto column = static_cast<uint32>(math::Clamp(
                (a.x + 500.0) / static_cast<double>(Step), 0.0, static_cast<double>(Side - 1)));
            const auto row = static_cast<uint32>(math::Clamp(
                (a.y + 500.0) / static_cast<double>(Step), 0.0, static_cast<double>(Side - 1)));
            const Vec3d outward = a - Vec3d(attachments[row * Side + column].transform.origin);
            ++checked;
            wrongFaces += Dot(face, outward) < 0.0 ? 1 : 0;
            wrongNormals +=
                Dot(normal, outward) <= 0.0 || math::Abs(normal.Length() - 1.0) > 1.0e-3 ? 1 : 0;
        }
    }

    REQUIRE(checked > 500);
    CHECK(wrongNormals == 0);
    // 거칠어진 표면에서는 가장자리의 삼각형 몇 개가 비스듬할 수 있다.
    CHECK(wrongFaces < checked / 100);
}

// 자세한 바탕 메시가 부품의 거친 뿌리와 한 묶음이 되어 갑자기 거칠어지지 않는다.
TEST(PolyteAssembly_JoinsWhenTheErrorsMatch) {
    SystemAllocator allocator;
    TestMesh ground(allocator);
    MakeTerrain(ground, 160, 1600.0f, 40.0f);
    TestMesh ball(allocator);
    MakeSphere(ball, 40, 80);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(21);
    for (uint32 index = 0; index < 40; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 800.0f, PlacementShape::Rotated);
        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.mesh = ground.Input();
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    float rootError = 0.0f;
    for (uint32 index = 0; index < FirstMeshCluster(dag); ++index) {
        rootError = math::Max(rootError, dag.set.clusters[index].lodError);
    }

    REQUIRE(rootError > 1.0f);
    // 부품의 뿌리만큼 거친 것과 함께 줄어드는 것은 이미 그만큼 거칠다.
    uint32 coarse = 0;
    for (uint32 number = dag.FirstMeshGroup(); number < dag.groups.Size(); ++number) {
        const PolyteClusterGroup& group = dag.groups[number];
        float lowest = group.attachmentCount != 0 ? rootError : PolyteRootError;
        float highest = group.attachmentCount != 0 ? rootError : 0.0f;
        for (const uint32 child : dag.Children(group)) {
            lowest = math::Min(lowest, dag.set.clusters[child].lodError);
            highest = math::Max(highest, dag.set.clusters[child].lodError);
        }

        CHECK(highest < rootError || lowest > rootError * 0.1f);
        coarse += group.childCount != 0 && highest >= rootError ? 1 : 0;
    }

    CHECK(coarse > 0);
}

TEST(PolyteAssembly_HandlesSmallShapes) {
    SystemAllocator allocator;
    TestMesh card(allocator);
    MakeCards(card, 1);
    TestMesh ball(allocator);
    MakeSphere(ball, 8, 16);
    TestMesh flat(allocator);
    CHECK(flat.positions.TryResize(3) && flat.normals.TryResize(3) && flat.texCoords.TryResize(3));
    for (uint32 triangle = 0; triangle < PolyteBakedPartTriangles + 1; ++triangle) {
        CHECK(flat.indices.TryPushBack(0) && flat.indices.TryPushBack(1) &&
              flat.indices.TryPushBack(2) && flat.sections.TryPushBack(0));
    }

    const PolyteAssemblyPartInput parts[] = {
        PartInputOf(card), PartInputOf(ball), PartInputOf(flat), {}};
    PolyteAttachment attachments[4];
    for (uint32 index = 0; index < 4; ++index) {
        attachments[index].part = index;
        attachments[index].transform.origin = Vec3(500.0f * static_cast<float>(index), 0.0f, 0.0f);
    }

    // 붙임 하나뿐이고 바탕 메시가 없다. 묶음에 cluster가 없고 멀리서도 부품을 그린다.
    PolyteAssemblyInput input;
    input.parts = Span<const PolyteAssemblyPartInput>(parts, 4);
    input.attachments = Span<const PolyteAttachment>(&attachments[1], 1);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    REQUIRE(dag.parts.Size() == 1 && dag.attachments.Size() == 1);
    CHECK(dag.parts[0].source == 1 && dag.parts[0].unmergedAttachments == 1);
    CHECK(dag.rootClusters == 1 && FirstMeshCluster(dag) == dag.set.clusters.Size());
    CHECK(dag.groups.Last().root && dag.groups.Last().childCount == 0);
    ForViews(dag, allocator,
             [&](const PolyteCutView&, const PolyteCut& cut) { CheckCovers(dag, cut, allocator); });

    // 남는 삼각형이 없는 부품과 빈 부품의 붙임은 버린다. 카드는 바탕 메시가 된다.
    input.attachments = Span<const PolyteAttachment>(attachments, 4);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.parts.Size() == 1 && dag.attachments.Size() == 1);
    CHECK(dag.leafTriangles == dag.parts[0].leafTriangles + 2);
    CHECK(dag.rootClusters == 1);

    // 부품이 있어도 붙임이 없으면 보통 메시와 같다.
    input.mesh = ball.Input();
    input.attachments = {};
    REQUIRE(BuildPolyteAssembly(input, dag));
    PolyteDag plain(allocator);
    REQUIRE(BuildPolyteDag(ball.Input(), plain));
    CHECK(SameAssembly(dag, plain) && dag.parts.IsEmpty());

    // 모두 비어 있으면 빈 계층이다.
    input.mesh = {};
    input.attachments = Span<const PolyteAttachment>(&attachments[2], 2);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CHECK(dag.groups.IsEmpty() && dag.set.clusters.IsEmpty() && dag.attachments.IsEmpty());
}

TEST(PolyteAssembly_WidensTheVertexFormat) {
    SystemAllocator allocator;
    TestMesh ground(allocator);
    MakeTerrain(ground, 30, 600.0f, 10.0f);
    TestMesh ball(allocator);
    MakeSphere(ball, 12, 24, 3);
    for (usize index = 0; index < ball.positions.Size(); ++index) {
        CHECK(ball.colors.TryPushBack(Vec4(0.25f, 0.5f, 0.75f, 1.0f)));
    }

    const PolyteAssemblyPartInput part = PartInputOf(ball);
    PolyteAttachment attachment;
    PolyteAssemblyInput input;
    input.mesh = ground.Input();
    input.mesh.vertices.texCoords = {};
    input.mesh.vertices.texCoordChannels = 0;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = Span<const PolyteAttachment>(&attachment, 1);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    const PolyteVertexFormat& format = dag.set.format;
    REQUIRE(format.colors && format.texCoordChannels == 1);
    const PolyteCluster& leaf = dag.set.clusters[FirstMeshCluster(dag)];
    REQUIRE(leaf.generatingGroup == PolyteNoGroup);
    const Span<const float> values = dag.set.Attributes(leaf);
    CHECK(values[format.ColorAt()] == 1.0f && values[format.ColorAt() + 3] == 1.0f);
    CHECK(values[format.UvAt(0)] == 0.0f && values[format.UvAt(0) + 1] == 0.0f);
    const Span<const float> partValues = dag.set.Attributes(dag.set.clusters[0]);
    CHECK(partValues[format.ColorAt()] == 0.25f && partValues[format.ColorAt() + 3] == 1.0f);
}

TEST(PolyteAssembly_VerticesFollowTheAttachedBone) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(30, PlacementShape::Any, 13);
    constexpr uint32 TrunkBones = 4;
    constexpr uint32 Bones = TrunkBones + 90;
    tree.FollowBones(TrunkBones, 1);
    const PolyteAssemblyInput input = tree.Input();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.boneCount == Bones && dag.set.format.influences == 3);
    const PolyteVertexFormat& format = dag.set.format;
    uint32 fromParts = 0;
    for (uint32 index = 0; index < dag.set.clusters.Size(); ++index) {
        const Span<const float> values = dag.set.Attributes(dag.set.clusters[index]);
        for (usize first = 0; first < values.Size(); first += format.Stride()) {
            const float* const row = &values[first];
            const float bone = row[format.InfluenceAt(0)];
            const float total = row[format.InfluenceAt(0) + 1] + row[format.InfluenceAt(1) + 1] +
                                row[format.InfluenceAt(2) + 1];
            // 부품 공간의 정점에는 영향이 없다.
            CHECK((total == 0.0f) == (index < FirstMeshCluster(dag)));
            if (bone >= static_cast<float>(TrunkBones)) {
                ++fromParts;
                CHECK(bone < static_cast<float>(Bones) && total == 4000.0f);
                CHECK(row[format.InfluenceAt(1)] == 1.0f && row[format.InfluenceAt(2)] == 0.0f);
            }
        }
    }

    CHECK(fromParts > 100);
}

// 붙임을 합쳐 만든 brick은 그 자리에 놓인 붙임의 본을 따른다.
TEST(PolyteAssembly_VoxelsFollowTheAttachedBone) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(40, PlacementShape::Any, 17);
    constexpr uint32 TrunkBones = 4;
    // 붙임마다 본이 다르다.
    tree.FollowBones(TrunkBones, 1);
    PolyteAssemblyInput input = tree.Input();
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.rayCount = 8;
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    uint32 followed = 0;
    for (uint32 index = FirstMeshCluster(dag); index < dag.set.clusters.Size(); ++index) {
        const PolyteCluster& cluster = dag.set.clusters[index];
        for (uint32 at = 0; at < cluster.brickCount; ++at) {
            const PolyteBrick& brick = dag.set.bricks[usize{cluster.firstBrick} + at];
            if (brick.bone < TrunkBones) {
                continue;
            }

            ++followed;
            REQUIRE(usize{brick.bone} < TrunkBones + tree.attachments.Size());
            const PolyteAttachment& attachment = tree.attachments[brick.bone - TrunkBones];
            const PolyteAssemblyPartInput& part = tree.parts[attachment.part];
            Vec3 partMin = part.vertices.positions[0];
            Vec3 partMax = partMin;
            for (const Vec3& position : part.vertices.positions) {
                partMin = Vec3(math::Min(partMin.x, position.x), math::Min(partMin.y, position.y),
                               math::Min(partMin.z, position.z));
                partMax = Vec3(math::Max(partMax.x, position.x), math::Max(partMax.y, position.y),
                               math::Max(partMax.z, position.z));
            }

            Vec3 placedMin{};
            Vec3 placedMax{};
            Placement(attachment.transform).Box(partMin, partMax, placedMin, placedMax);
            const float size = cluster.voxelSize;
            const Vec3 low = Vec3(static_cast<float>(brick.x), static_cast<float>(brick.y),
                                  static_cast<float>(brick.z)) *
                             size;
            // 상자와 brick이 겹친다. 칸 하나는 표면을 찾는 반지름의 여유다.
            const float reach = size * static_cast<float>(PolyteBrickSide + 1);
            CHECK(low.x + reach >= placedMin.x && low.x - size <= placedMax.x);
            CHECK(low.y + reach >= placedMin.y && low.y - size <= placedMax.y);
            CHECK(low.z + reach >= placedMin.z && low.z - size <= placedMax.z);
        }
    }

    CHECK(followed > 20);
}

TEST(PolyteAssembly_BytesDoNotDependOnThreads) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(40, PlacementShape::Any, 17);
    PolyteAssemblyInput input = tree.Input();
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.rayCount = 8;
    PolyteDag serial(allocator);
    REQUIRE(BuildPolyteAssembly(input, serial));
    CheckHierarchy(serial);
    CHECK(VoxelClusters(serial, FirstMeshCluster(serial)) > 0);
    constexpr uint32 WorkerCounts[] = {1, 7};
    for (const uint32 workers : WorkerCounts) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        input.mesh.scheduler = &scheduler;
        input.mesh.scratch = &allocator;
        PolyteDag parallel(allocator);
        REQUIRE(BuildPolyteAssembly(input, parallel));
        REQUIRE(scheduler.Shutdown());
        CHECK(SameAssembly(serial, parallel));
    }
}

// 잎 다발을 붙인 것과 펼친 메시 하나는 멀리서 같은 칸을 채운다.
TEST(PolyteAssembly_VoxelsMatchTheFlattenedMesh) {
    SystemAllocator allocator;
    TestMesh leaves(allocator);
    MakeLeaves(leaves, 400, 60.0f, 8.0f);
    const PolyteAssemblyPartInput part = PartInputOf(leaves);
    TestMesh flat(allocator);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(31);
    for (uint32 index = 0; index < 24; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 250.0f, PlacementShape::Any);
        CHECK(attachments.TryPushBack(attachment));
        const Placement placement(attachment.transform);
        const auto first = static_cast<uint32>(flat.positions.Size());
        for (usize vertex = 0; vertex < leaves.positions.Size(); ++vertex) {
            const Vec3d normal = placement.Normal(Vec3d(leaves.normals[vertex]));
            CHECK(
                flat.positions.TryPushBack(Vec3(placement.Point(Vec3d(leaves.positions[vertex])))));
            CHECK(flat.normals.TryPushBack(Vec3(normal / normal.Length())));
            CHECK(flat.texCoords.TryPushBack(leaves.texCoords[vertex]));
        }

        const uint32 second = placement.IsMirrored() ? 2 : 1;
        for (uint32 corner = 0; corner < leaves.indices.Size(); corner += 3) {
            CHECK(flat.indices.TryPushBack(first + leaves.indices[corner]) &&
                  flat.indices.TryPushBack(first + leaves.indices[corner + second]) &&
                  flat.indices.TryPushBack(first + leaves.indices[corner + 3 - second]) &&
                  flat.sections.TryPushBack(leaves.sections[corner / 3]));
        }
    }

    PolyteAssemblyInput input;
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.rayCount = 32;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    PolyteDagInput flatInput = flat.Input();
    flatInput.voxels = input.mesh.voxels;
    PolyteDag plain(allocator);
    REQUIRE(BuildPolyteDag(flatInput, plain));
    CHECK(dag.leafTriangles == plain.leafTriangles && dag.leafTriangles == 24u * 800);
    CHECK(math::Abs(dag.surfaceArea - plain.surfaceArea) < plain.surfaceArea * 0.2);
    // 가리는 넓이의 어림이다: voxel 수 × 크기². 오차가 비슷한 단계끼리 견준다.
    const auto areaAt = [&](const PolyteDag& from, double error) {
        PolyteCutView view;
        view.eye = Vec3d(1.0e7, 0.0, 0.0);
        view.pixelsPerUnit = 1.0e7 / error;
        PolyteCut cut(allocator);
        CHECK(SelectPolyteCut(from, view, cut));
        CheckCovers(from, cut, allocator);
        double area = 0.0;
        for (usize index = 0; index < cut.clusters.Size(); ++index) {
            const PolyteCluster& cluster = from.set.clusters[cut.clusters[index]];
            const uint32 number = cut.attachments[index];
            const double scale = number == PolyteNoAttachment
                                     ? 1.0
                                     : Placement(from.attachments[number].transform).AreaScale();
            const auto size = static_cast<double>(cluster.voxelSize);
            area += scale * (cluster.IsVoxels() ? size * size * cluster.vertexCount
                                                : static_cast<double>(cluster.surfaceArea) * 0.5);
        }

        return area;
    };
    constexpr double Errors[] = {6.0, 15.0, 40.0};
    for (const double error : Errors) {
        const double assembled = areaAt(dag, error);
        const double flattened = areaAt(plain, error);
        CHECK(assembled > flattened * 0.7 && assembled < flattened * 1.4);
    }

    CHECK(dag.set.clusters.Last().IsVoxels() && dag.rootClusters == 1);

    // 부품의 뿌리는 메시의 뿌리처럼 더 작게 줄이지 않는다. 줄이면 조립한 메시가 거친 뿌리에서
    // 시작해 필요한 것보다 거칠어진다.
    PolyteDagInput aloneInput = leaves.Input();
    aloneInput.voxels = input.mesh.voxels;
    PolyteDag alone(allocator);
    REQUIRE(BuildPolyteDag(aloneInput, alone));
    const PolyteCluster& partRoot = dag.set.clusters[dag.parts[0].clusterCount - 1];
    CHECK(alone.rootClusters == 1 && dag.parts[0].rootClusters == 1 && partRoot.IsVoxels());
    CHECK(alone.set.clusters.Last().brickCount < partRoot.brickCount);
    CHECK(alone.set.clusters.Size() > dag.parts[0].clusterCount);
}

// 닫힌 메시에 닫힌 부품을 붙이면, 붙임을 합쳐 줄인 단계에서도 틈이 없다.
TEST(PolyteAssembly_MergedAttachmentsStayWatertight) {
    SystemAllocator allocator;
    TestMesh ground(allocator);
    MakeSphere(ground, 100, 200);
    for (Vec3& position : ground.positions) {
        position = position * 8.0f;
    }

    TestMesh ball(allocator);
    MakeSphere(ball, 16, 32);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(83);
    for (uint32 index = 0; index < 60; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 700.0f, PlacementShape::Rotated);
        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.mesh = ground.Input();
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    CHECK(dag.rootClusters == 1);
    uint32 merged = 0;
    ForViews(dag, allocator, [&](const PolyteCutView&, const PolyteCut& cut) {
        CheckCovers(dag, cut, allocator);
        PolyteFallbackMesh drawn(allocator);
        for (usize index = 0; index < cut.clusters.Size(); ++index) {
            const PolyteCluster& cluster = dag.set.clusters[cut.clusters[index]];
            const uint32 number = cut.attachments[index];
            const auto first = static_cast<uint32>(drawn.positions.Size());
            for (const Vec3& position : dag.set.Positions(cluster)) {
                CHECK(drawn.positions.TryPushBack(
                    number == PolyteNoAttachment ? position
                                                 : Vec3(Placement(dag.attachments[number].transform)
                                                            .Point(Vec3d(position)))));
            }

            for (const uint8 corner : dag.set.Triangles(cluster)) {
                CHECK(drawn.indices.TryPushBack(first + corner));
            }
        }

        CHECK(OpenEdges(drawn, allocator) == 0);
        merged += cut.attachments.Last() == PolyteNoAttachment ? 1 : 0;
    });
    // 붙임이 모두 합쳐진 단계도 그렸다.
    CHECK(merged > 0);
}

// 뿌리가 많이 남은 부품은 합치지 않고 끝까지 그린다. voxel 크기가 상한을 넘는 거대한 부품을 아주
// 작게 놓으면 부품은 줄지 못한다.
TEST(PolyteAssembly_KeepsPartsWithManyRoots) {
    SystemAllocator allocator;
    constexpr float Huge = 1.0e11f;
    TestMesh giant(allocator);
    MakeSphere(giant, 40, 80);
    for (Vec3& position : giant.positions) {
        position = position * Huge;
    }

    TestMesh ball(allocator);
    MakeSphere(ball, 12, 24);
    const PolyteAssemblyPartInput parts[] = {PartInputOf(giant), PartInputOf(ball)};
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(41);
    for (uint32 index = 0; index < 60; ++index) {
        PolyteAttachment attachment;
        attachment.part = index % 2;
        attachment.transform = RandomPlacement(random, 500.0f, PlacementShape::Rotated);
        if (attachment.part == 0) {
            attachment.transform.axisX = attachment.transform.axisX / Huge;
            attachment.transform.axisY = attachment.transform.axisY / Huge;
            attachment.transform.axisZ = attachment.transform.axisZ / Huge;
        }

        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.level = 1;
    input.mesh.voxels.rayCount = 4;
    input.parts = Span<const PolyteAssemblyPartInput>(parts, 2);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    REQUIRE(dag.parts.Size() == 2);
    CHECK(dag.parts[0].rootClusters > PolyteMaxPartRoots);
    CHECK(dag.parts[0].unmergedAttachments == 30 && dag.parts[1].unmergedAttachments == 0);
    CHECK(dag.rootClusters == 30 * dag.parts[0].rootClusters + 1);
    ForViews(dag, allocator,
             [&](const PolyteCutView&, const PolyteCut& cut) { CheckCovers(dag, cut, allocator); });
}

// 거친 붙임은 자세한 붙임이 그만큼 거칠어진 뒤에 끼운다. 바로 함께 묶으면 자세한 것이 갑자기
// 거칠어진다.
TEST(PolyteAssembly_FineAttachmentsMergeFirst) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 24, 48);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(57);
    constexpr float Coarse = 30.0f;
    for (uint32 index = 0; index < 160; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 3000.0f, PlacementShape::Rotated);
        if (index % 2 != 0) {
            attachment.transform.axisX = attachment.transform.axisX * Coarse;
            attachment.transform.axisY = attachment.transform.axisY * Coarse;
            attachment.transform.axisZ = attachment.transform.axisZ * Coarse;
        }

        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    REQUIRE(dag.rootClusters == 1 && dag.attachments.Size() == attachments.Size());
    uint32 mixed = 0;
    for (uint32 number = dag.FirstMeshGroup(); number < dag.groups.Size(); ++number) {
        uint32 kinds = 0;
        for (const uint32 attachment : dag.Attachments(dag.groups[number])) {
            kinds |= dag.attachments[attachment].stretch > Coarse * 0.5f ? 2u : 1u;
        }

        mixed += kinds == 3u ? 1 : 0;
    }

    CHECK(mixed == 0);
}

// 이미 묶던 cluster와 함께 묶이는 붙임은 그 cluster가 붙임만큼 거칠어진 뒤에 끼운다.
TEST(PolyteAssembly_AttachmentsJoinCoarseClusters) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 24, 48);
    const PolyteAssemblyPartInput part = PartInputOf(ball);
    // 크기가 조금씩 이어져야 단계마다 새 붙임이 앞 단계의 cluster와 만난다.
    constexpr uint32 Count = 160;
    constexpr float Largest = 30.0f;
    const uint64 seeds[] = {57, 58, 59, 60};
    for (const uint64 seed : seeds) {
        Array<PolyteAttachment> attachments(allocator);
        RandomStream random(seed);
        for (uint32 index = 0; index < Count; ++index) {
            PolyteAttachment attachment;
            attachment.transform = RandomPlacement(random, 3000.0f, PlacementShape::Rotated);
            const float size =
                1.0f + (Largest - 1.0f) * static_cast<float>(index) / static_cast<float>(Count);
            attachment.transform.axisX = attachment.transform.axisX * size;
            attachment.transform.axisY = attachment.transform.axisY * size;
            attachment.transform.axisZ = attachment.transform.axisZ * size;
            CHECK(attachments.TryPushBack(attachment));
        }

        PolyteAssemblyInput input;
        input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
        input.attachments = attachments.View();
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteAssembly(input, dag));
        CheckHierarchy(dag);
        const float partError = dag.set.clusters[dag.parts[0].clusterCount - 1].lodError;
        REQUIRE(partError > 0.0f);
        uint32 together = 0;
        uint32 coarse = 0;
        for (uint32 number = dag.FirstMeshGroup(); number < dag.groups.Size(); ++number) {
            const PolyteClusterGroup& group = dag.groups[number];
            if (group.attachmentCount == 0) {
                continue;
            }

            const PolyteAttachment& first = dag.attachments[dag.Attachments(group)[0]];
            for (const uint32 child : dag.Children(group)) {
                ++together;
                coarse +=
                    dag.set.clusters[child].lodError > partError * first.stretch * 0.5f ? 1 : 0;
            }
        }

        // 묶는 이웃은 자리로 고르므로 몇은 더 자세할 수 있다.
        CHECK(together >= 4 && coarse * 2 > together);
    }
}

// 뿌리가 여럿인 부품은 뿌리의 수만큼 자리를 차지한다: 한 묶음에서 펴는 cluster가 상한을 넘지
// 않는다.
TEST(PolyteAssembly_CountsEveryRootOfAPart) {
    SystemAllocator allocator;
    constexpr float Huge = 1.0e11f;
    TestMesh giant(allocator);
    MakeSphere(giant, 16, 32);
    for (Vec3& position : giant.positions) {
        position = position * Huge;
    }

    const PolyteAssemblyPartInput part = PartInputOf(giant);
    Array<PolyteAttachment> attachments(allocator);
    RandomStream random(59);
    for (uint32 index = 0; index < 60; ++index) {
        PolyteAttachment attachment;
        attachment.transform = RandomPlacement(random, 500.0f, PlacementShape::Rotated);
        attachment.transform.axisX = attachment.transform.axisX / Huge;
        attachment.transform.axisY = attachment.transform.axisY / Huge;
        attachment.transform.axisZ = attachment.transform.axisZ / Huge;
        CHECK(attachments.TryPushBack(attachment));
    }

    PolyteAssemblyInput input;
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.level = 1;
    input.mesh.voxels.rayCount = 4;
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = attachments.View();
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
    REQUIRE(dag.parts.Size() == 1);
    REQUIRE(dag.parts[0].rootClusters > 2 && dag.parts[0].rootClusters <= PolyteMaxPartRoots);
    CHECK(dag.parts[0].unmergedAttachments == 0);
    for (uint32 number = dag.FirstMeshGroup(); number < dag.groups.Size(); ++number) {
        const PolyteClusterGroup& group = dag.groups[number];
        const uint32 opened = group.childCount + group.attachmentCount * dag.parts[0].rootClusters;
        CHECK(group.root || opened <= PolyteGroupMaxClusters);
    }
}

TEST(PolyteAssembly_TrimsPartsTogether) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(50, PlacementShape::Any, 23);
    // 가장 크게 놓은 것이 부품의 자세함을 정한다.
    PolyteAttachmentTransform& large = tree.attachments[0].transform;
    large.axisX = large.axisX * 6.0f;
    large.axisY = large.axisY * 6.0f;
    large.axisZ = large.axisZ * 6.0f;
    PolyteDag whole(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), whole));
    // 화면에서도 놓은 크기로 잰다. 크게 놓은 것은 부품에 적힌 오차보다 크게 보인다.
    uint32 placedClusters = 0;
    ForViews(whole, allocator, [&](const PolyteCutView& view, const PolyteCut& cut) {
        for (usize index = 0; index < cut.clusters.Size(); ++index) {
            const PolyteCluster& cluster = whole.set.clusters[cut.clusters[index]];
            // 잎보다 자세한 것은 없으므로 잎은 허용 오차를 넘을 수 있다.
            if (cut.attachments[index] != 0 || cluster.generatingGroup == PolyteNoGroup) {
                continue;
            }

            const Placement placement(large);
            CHECK(PolytePixelError(view, placement.Sphere(cluster.lodSphere),
                                   placement.Length(cluster.lodError)) <= view.maxPixelError);
            ++placedClusters;
        }
    });
    CHECK(placedClusters > 0);
    constexpr float Errors[] = {2.0f, 10.0f, 60.0f};
    uint64 previous = whole.leafTriangles;
    for (const float error : Errors) {
        PolyteDag dag(allocator);
        REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
        PolyteCutTarget target;
        target.error = error;
        PolyteCut cut(allocator);
        REQUIRE(FindPolyteCut(dag, target, cut));
        CHECK(cut.error < error);
        // 오차는 놓은 크기로 잰다. 가장 크게 놓은 것도 목표를 지킨다.
        for (usize index = 0; index < cut.clusters.Size(); ++index) {
            const double lodError = dag.set.clusters[cut.clusters[index]].lodError;
            const uint32 number = cut.attachments[index];
            const double placed =
                number == PolyteNoAttachment
                    ? lodError
                    : Placement(dag.attachments[number].transform).Length(lodError);
            CHECK(placed < error);
        }

        REQUIRE(TrimPolyteDag(dag, target));
        CheckHierarchy(dag, true);
        CHECK(dag.leafTriangles < previous);
        CHECK(dag.leafTriangles >= cut.triangleCount);
        CHECK(dag.rootClusters == whole.rootClusters);
        previous = dag.leafTriangles;
        PolyteCut leaves(allocator);
        REQUIRE(FindPolyteCut(dag, {}, leaves));
        CheckCovers(dag, leaves, allocator);
        CHECK(leaves.triangleCount == dag.leafTriangles && leaves.error < error);
        ForViews(dag, allocator, [&](const PolyteCutView&, const PolyteCut& seen) {
            CheckCovers(dag, seen, allocator);
        });
    }

    // 붙임이 모두 거친 단계로 바뀌면 부품도 남지 않는다.
    PolyteCutTarget coarse;
    coarse.triangles = 100;
    REQUIRE(TrimPolyteDag(whole, coarse));
    CheckHierarchy(whole, true);
    CHECK(whole.parts.IsEmpty() && whole.attachments.IsEmpty() && whole.leafTriangles > 100);
}

TEST(PolyteAssembly_FallbackPlacesTheParts) {
    SystemAllocator allocator;
    TestTree tree(allocator);
    tree.Fill(20, PlacementShape::Any, 29);
    PolyteDag dag(allocator);
    REQUIRE(BuildPolyteAssembly(tree.Input(), dag));
    constexpr uint32 Targets[] = {600, 20000};
    for (const uint32 target : Targets) {
        PolyteFallbackSettings settings;
        settings.targetTriangles = target;
        PolyteFallbackMesh fallback(allocator);
        REQUIRE(BuildPolyteFallback(dag, settings, fallback));
        CheckShape(fallback);
        CHECK(fallback.indices.Size() / 3 <= target && fallback.indices.Size() / 3 > target / 2);
        Vec3 low = fallback.positions[0];
        Vec3 high = low;
        for (const Vec3& position : fallback.positions) {
            low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                       math::Min(low.z, position.z));
            high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                        math::Max(high.z, position.z));
        }

        // 부품을 제자리에 놓았으면 상자가 원본과 비슷하다. 토러스만이면 훨씬 작다.
        const Vec3 size = high - low;
        const Vec3 wanted = dag.boxMax - dag.boxMin;
        CHECK(size.x > wanted.x * 0.7f && size.y > wanted.y * 0.7f && size.z > wanted.z * 0.7f);
        CHECK(size.x < wanted.x * 1.1f && size.y < wanted.y * 1.1f && size.z < wanted.z * 1.1f);
    }
}

TEST(PolyteAssembly_RejectsWrongInput) {
    SystemAllocator allocator;
    TestMesh ball(allocator);
    MakeSphere(ball, 8, 16);
    PolyteAssemblyPartInput part = PartInputOf(ball);
    PolyteAttachment attachment;
    PolyteAssemblyInput input;
    input.mesh = ball.Input();
    input.parts = Span<const PolyteAssemblyPartInput>(&part, 1);
    input.attachments = Span<const PolyteAttachment>(&attachment, 1);
    PolyteDag dag(allocator);
    const auto rejected = [&]() {
        auto built = BuildPolyteAssembly(input, dag);
        return !built && built.Error() == ErrorCode::InvalidArgument && dag.groups.IsEmpty();
    };
    attachment.part = 1;
    CHECK(rejected());
    attachment.part = 0;
    attachment.transform.axisZ = Vec3(1.0f, 1.0f, 0.0f);
    CHECK(rejected());
    attachment.transform.axisZ = Vec3(0.0f, 0.0f, platform::PlatformMath::Infinity<float>());
    CHECK(rejected());
    attachment.transform = {};
    // 본이 움직이지 않는 메시에는 본을 주지 않는다.
    attachment.influenceCount = 1;
    attachment.weights[0] = 1;
    CHECK(rejected());
    TestSkin skin(allocator);
    skin.Fill(ball, 1, 2);
    input.mesh = skin.InputOf(ball);
    attachment.bones[0] = 2;
    CHECK(rejected());
    attachment.bones[0] = 1;
    attachment.weights[0] = 0;
    CHECK(rejected());
    attachment.influenceCount = 0;
    CHECK(rejected());
    attachment.influenceCount = PolyteMaxInfluences + 1;
    CHECK(rejected());
    attachment.influenceCount = 1;
    attachment.weights[0] = 1;
    // 부품 자신의 스킨은 받지 않는다.
    part.vertices = skin.InputOf(ball).vertices;
    CHECK(rejected());
    part = PartInputOf(ball);
    input.mesh.explicitTangents = true;
    CHECK(rejected());
    input.mesh.explicitTangents = false;
    part.indices = part.indices.Slice(0, part.indices.Size() - 1);
    CHECK(rejected());
    part = PartInputOf(ball);
    Array<PolyteAttachment> many(allocator);
    CHECK(many.TryResize(PolyteMaxAttachments + 1));
    input.attachments = many.View();
    CHECK(rejected());
    input.attachments = Span<const PolyteAttachment>(&attachment, 1);
    REQUIRE(BuildPolyteAssembly(input, dag));
    CheckHierarchy(dag);
}

TEST(PolyteAssembly_FailedAllocationsLeaveTheResult) {
    SystemAllocator system;
    TestTree tree(system);
    tree.FillSmall(47);
    PolyteAssemblyInput input = tree.Input();
    input.mesh.voxels.enabled = true;
    input.mesh.voxels.rayCount = 1;
    PolyteDag expected(system);
    REQUIRE(BuildPolyteAssembly(input, expected));
    CheckHierarchy(expected);
    test::NFailAllocator failing(system);
    failing.DisableFailure();
    PolyteDag dag(failing);
    REQUIRE(BuildPolyteAssembly(input, dag));
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 100);
    for (uint64 attempt = 1; attempt <= attempts;
         attempt += attempt < 100 ? 1 : 1 + attempts / 197) {
        PolyteDag out(failing);
        failing.FailOnAttempt(attempt);
        auto built = BuildPolyteAssembly(input, out);
        failing.DisableFailure();
        CHECK(!built && built.Error() == ErrorCode::OutOfMemory);
        CHECK(out.set.clusters.IsEmpty() && out.groups.IsEmpty() && out.attachments.IsEmpty());
    }

    REQUIRE(BuildPolyteAssembly(input, dag));
    CHECK(SameAssembly(expected, dag));
}

} // namespace polyte_assembly_tests_file
