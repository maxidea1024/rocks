#include "RetargetAlignBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MeshSource/MeshSource.h>
#include <PoseRetargetTools/RetargetMeshPoints.h>
#include <PoseRetargetTools/RetargetPoseAlign.h>
#include <TestSupport/Test.h>

// 정점의 무게중심으로 리타깃 pose를 맞추는 시험이다(Docs/Design/PoseRetarget 7.4절의 Mesh).
namespace rocks {
namespace retarget_mesh_align_tests_file {

using namespace retarget_test;
using Issue = RetargetAlignIssue::Kind;

// 팔 하나다. shoulder(1) ← elbow(2) ← wrist(3)이고 몸(root 0)에서 +Y로 뻗는다.
void FillArm(AlignBench& bench) noexcept {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        TestSkeleton& skeleton = bench.Skeleton(side);
        int32 parent = static_cast<int32>(skeleton.Add("root", -1, Vec3::Zero()));
        for (const StringView name : {"shoulder", "elbow", "wrist"}) {
            parent = static_cast<int32>(skeleton.Add(name, parent, Vec3(0.0f, 10.0f, 0.0f)));
        }

        bench.scene.AddChain(side, "arm", "shoulder", "wrist");
    }

    bench.scene.Map("arm", "arm");
}

struct TestVertex {
    Vec3 position;
    std::initializer_list<BoneInfluence> influences;
};

bool FillMesh(MeshSource& mesh, std::initializer_list<TestVertex> vertices) noexcept {
    const auto weights = mesh.AddAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights,
                                           MeshValueType::BoneInfluences, 1);
    bool isMade = weights.IsOk();
    for (const TestVertex& vertex : vertices) {
        const auto added = isMade ? mesh.AddVertex(vertex.position)
                                  : Result<uint32>::Failure(ErrorCode::InvalidArgument);
        isMade = added && mesh.SetInfluences(weights.Value(), added.Value(),
                                             Span<const BoneInfluence>(vertex.influences.begin(),
                                                                       vertex.influences.size()));
    }

    return isMade;
}

constexpr uint16 Whole = BoneWeightTotal;
constexpr uint16 Most = 50000;
constexpr uint16 Rest = Whole - Most;

} // namespace retarget_mesh_align_tests_file

using namespace retarget_mesh_align_tests_file;

// 가장 무거운 본으로 모은다. 0인 가중치와 가중치가 없는 정점은 세지 않는다.
TEST(RetargetMeshPoints_GathersByTheHeaviestBone) {
    SystemAllocator allocator;
    MeshSource mesh(allocator);
    RetargetMeshPoints points(allocator);
    REQUIRE(points.Build(mesh, 4) && points.IsEmpty());
    REQUIRE(FillMesh(mesh, {{Vec3(1.0f, 0.0f, 0.0f), {{1, Whole}, {3, 0}}},
                            {Vec3(3.0f, 0.0f, 0.0f), {{2, Rest}, {1, Most}}},
                            {Vec3(5.0f, 0.0f, 0.0f), {{2, Whole}}},
                            {Vec3(7.0f, 0.0f, 0.0f), {}}}));
    REQUIRE(points.Build(mesh, 4));
    REQUIRE(points.Parts().Size() == 3);
    double weight = 0.0;
    for (const RetargetMeshPoints::Part& part : points.Parts()) {
        weight += part.weight;
        if (part.dominant == 1 && part.bone == 1) {
            const double share = static_cast<double>(Most) / static_cast<double>(Whole);
            CHECK(math::Abs(part.weight - (1.0 + share)) < 1.0e-9);
            CHECK(math::Abs(part.weightedPosition.x - (1.0 + 3.0 * share)) < 1.0e-9);
        }
    }

    CHECK(math::Abs(weight - 3.0) < 1.0e-9);

    // 본 수를 넘는 번호면 비운다.
    auto wrong = points.Build(mesh, 2);
    CHECK(!wrong && wrong.Error() == ErrorCode::CorruptData && points.IsEmpty());
}

// 본에서 무게중심으로 가는 방향이 상대와 같아진다. 정점은 지금의 pose로 옮겨서 잰다.
TEST(RetargetMeshAlign_TurnsTowardTheCenter) {
    AlignBench bench;
    FillArm(bench);
    REQUIRE(bench.scene.Bind());
    SystemAllocator allocator;
    // 원본의 살은 팔을 따라 있고, 대상의 살은 팔에서 45도 들려 있다.
    MeshSource straight(allocator);
    MeshSource raised(allocator);
    REQUIRE(FillMesh(straight, {{Vec3(0.0f, 15.0f, 0.0f), {{1, Whole}}},
                                {Vec3(0.0f, 25.0f, 0.0f), {{2, Whole}}},
                                {Vec3(0.0f, 35.0f, 0.0f), {{3, Whole}}}}));
    REQUIRE(FillMesh(raised, {{Vec3(0.0f, 20.0f, 10.0f), {{1, Whole}}},
                              {Vec3(0.0f, 30.0f, 10.0f), {{2, Whole}}},
                              {Vec3(0.0f, 40.0f, 10.0f), {{3, Whole}}}}));
    RetargetMeshPoints sourcePoints(allocator);
    RetargetMeshPoints targetPoints(allocator);
    REQUIRE(sourcePoints.Build(straight, 4) && targetPoints.Build(raised, 4));

    // 원본의 어깨를 위로 30도 돌려 두었다. 손목만 고르면 손목의 방향만 맞는다.
    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> / 6.0);
    bench.Turn(RetargetSide::Source, "shoulder", turned);
    RetargetAlignInput input = bench.Input(RetargetSide::Target);
    input.align.points = &targetPoints;
    input.match.points = &sourcePoints;
    const Name wrist = bench.scene.Intern("wrist");
    auto made = AlignRetargetPose(input, RetargetAlignMethod::Mesh, Span<const Name>(&wrist, 1),
                                  bench.scene.names, bench.issues, allocator);
    REQUIRE(made && made.Value().rotations.Size() == 1 && bench.issues.IsEmpty());
    const Vec3d forward = turned.RotateVector(Vec3d(0.0, 1.0, 0.0));
    const Vec3d skin = made.Value().rotations[0].rotation.RotateVector(
        Vec3d(0.0, 10.0, 10.0).NormalizedOr(Vec3d::Zero()));
    CHECK(Dot(forward, skin) > 1.0 - 1.0e-6);

    // 모두 맞추면 본마다 자기와 자손의 살로 잰다. 손목까지 맞춘 뒤의 손목의 살은 원본과 나란하다.
    made = AlignRetargetPose(input, RetargetAlignMethod::Mesh, {}, bench.scene.names, bench.issues,
                             allocator);
    REQUIRE(made && made.Value().rotations.Size() == 3 && bench.issues.IsEmpty());
    Quatd component = Quatd::Identity();
    for (const RetargetBoneRotation& row : made.Value().rotations) {
        component = component * row.rotation;
    }

    CHECK(Dot(forward, component.RotateVector(Vec3d(0.0, 10.0, 10.0).NormalizedOr(Vec3d::Zero()))) >
          1.0 - 1.0e-6);
}

TEST(RetargetMeshAlign_ReportsMissingVertices) {
    AlignBench bench;
    FillArm(bench);
    REQUIRE(bench.scene.Bind());
    const Quatd turned = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), 0.3);
    bench.Turn(RetargetSide::Target, "elbow", turned);
    bench.targetPose.pelvisOffset = Vec3(1.0f, 0.0f, 0.0f);

    // 정점을 읽지 못했으면 아무것도 바꾸지 않는다.
    REQUIRE(bench.Align(RetargetAlignMethod::Mesh));
    CHECK(bench.issues.Size() == 2 &&
          bench.HasIssue(Issue::NoMeshPoints, "", RetargetSide::Target) &&
          bench.HasIssue(Issue::NoMeshPoints, "", RetargetSide::Source));
    CHECK(bench.RowOf(RetargetSide::Target, "elbow") == turned &&
          bench.targetPose.pelvisOffset == Vec3(1.0f, 0.0f, 0.0f));

    // 원본의 손목에는 살이 없다. 그 본만 건너뛴다.
    SystemAllocator allocator;
    MeshSource whole(allocator);
    MeshSource handless(allocator);
    REQUIRE(FillMesh(whole, {{Vec3(0.0f, 20.0f, 10.0f), {{1, Whole}}},
                             {Vec3(0.0f, 45.0f, 10.0f), {{3, Whole}}}}));
    REQUIRE(FillMesh(handless, {{Vec3(0.0f, 30.0f, 0.0f), {{2, Whole}}}}));
    RetargetMeshPoints sourcePoints(allocator);
    RetargetMeshPoints targetPoints(allocator);
    REQUIRE(sourcePoints.Build(handless, 4) && targetPoints.Build(whole, 4));
    RetargetAlignInput input = bench.Input(RetargetSide::Target);
    input.align.points = &targetPoints;
    input.match.points = &sourcePoints;
    bench.issues.Clear();
    auto made = AlignRetargetPose(input, RetargetAlignMethod::Mesh, {}, bench.scene.names,
                                  bench.issues, allocator);
    REQUIRE(made);
    CHECK(bench.issues.Size() == 1 &&
          bench.HasIssue(Issue::NoVertices, "wrist", RetargetSide::Source));
    CHECK(made.Value().rotations.Size() == 2);
}

} // namespace rocks
