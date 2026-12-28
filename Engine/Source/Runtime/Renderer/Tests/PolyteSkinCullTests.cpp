#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <PolyteData/PolytePageView.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteRasterReference.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <TestSupport/Test.h>

#include "../Private/PolyteSkinReference.h"
#include "PolyteCullTestScene.h"

// 본이 움직이는 Polyte의 상자, culling, 래스터 기준의 시험이다(Docs/Design/Polyte 8.5–8.6절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_cull_test;

namespace polyte_skin_cull_tests_file {
namespace {

using polyte_reference::Box;
using polyte_reference::SkinPose;

constexpr uint32 SkinBones = 24;
constexpr uint32 SkinSections = 2;
constexpr IntVec2 SkinViewSize{320, 180};

// 본 하나의 움직임이다: 앞의 본에 이어 관절에서 돌고 늘어난다.
struct Joint {
    double pitch = 0.0;
    double roll = 0.0;
    double scale = 1.0;
    Vec3d move;
};

// 반지름 100 cm 구를 z를 따라 늘어선 본들이 움직인다.
struct SkinScene {
    SkinScene(Allocator& allocatorIn, uint32 influences)
        : allocator(allocatorIn), mesh(allocatorIn), source(allocatorIn, mesh),
          streaming(allocatorIn), gpu(allocatorIn), scene(allocatorIn), skin(allocatorIn),
          choices(allocatorIn), visible(allocatorIn), pixels(allocatorIn) {
        polyte_test::TestMesh sphere(allocator);
        polyte_test::MakeSphere(sphere, 80, 160, SkinSections);
        polyte_test::TestSkin weights(allocator);
        weights.Fill(sphere, influences, SkinBones);
        mesh.Build(sphere, SkinSections, 1, &weights);
        streaming.SetLoadAll(true);
        streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        Step();
        while (streaming.Stats().rootPages + streaming.Stats().streamingPages < mesh.PageCount()) {
            source.CompleteAll();
            Step();
        }

        AppendCullInstance(scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
        scene[GpuSceneBoundsExtentFloat4] = shader::ShaderFloat4{600.0f, 600.0f, 600.0f, 0.0f};
        scene[GpuSceneBoundsPadFloat4].y = 1.0f;
        Pose(Joint{});
    }

    void Step() {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    }

    void Pose(const Joint& joint) {
        REQUIRE(skin.TryResize(1 + usize{2} * SkinBones * SkinRecordBoneElements));
        skin[0] =
            shader::ShaderFloat4{1.0f, static_cast<float>(1 + SkinBones * SkinRecordBoneElements),
                                 static_cast<float>(SkinBones), SkinNoMorph};
        Mat4d parent = Mat4d::Translation(joint.move);
        for (uint32 bone = 0; bone < SkinBones; ++bone) {
            const Vec3d at(0.0, 0.0, -100.0 + 200.0 * bone / (SkinBones - 1));
            const Mat4d turn =
                MakeRotation(Rotator<double>(joint.pitch, 0.0, joint.roll).ToQuaternion());
            parent = Mat4d::Translation(-at) * Mat4d::Scale(Vec3d::Splat(joint.scale)) * turn *
                     Mat4d::Translation(at) * parent;
            for (uint32 column = 0; column < SkinRecordBoneElements; ++column) {
                const shader::ShaderFloat4 values{static_cast<float>(parent.At(0, column)),
                                                  static_cast<float>(parent.At(1, column)),
                                                  static_cast<float>(parent.At(2, column)),
                                                  static_cast<float>(parent.At(3, column))};
                const usize element = 1 + usize{bone} * SkinRecordBoneElements + column;
                skin[element] = values;
                skin[element + usize{SkinBones} * SkinRecordBoneElements] = values;
            }
        }
    }

    PolyteCullReferenceInputs CullInputs() const {
        PolyteCullReferenceInputs inputs;
        inputs.tables.pages = gpu.pages.View();
        inputs.tables.hierarchy = gpu.hierarchy.View();
        inputs.tables.meshes = gpu.rows.View();
        inputs.tables.leaves = gpu.leaves.View();
        inputs.scene = scene.View();
        inputs.skin = skin.View();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        inputs.views = Span<const PolyteCullView>(&view, 1);
        return inputs;
    }

    void Select() {
        choices.Clear();
        REQUIRE(SelectPolyteClusters(CullInputs(), choices));
        visible.Clear();
        REQUIRE(visible.TryResize(choices.Size() * polyte_layout::PolyteItemWords));
        for (usize index = 0; index < choices.Size(); ++index) {
            uint32* const item = &visible[index * polyte_layout::PolyteItemWords];
            item[0] = choices[index].row;
            item[1] = choices[index].cluster;
            item[2] = choices[index].view;
        }
    }

    PolyteRasterReferenceInputs RasterInputs() const {
        PolyteRasterReferenceInputs inputs;
        inputs.pages = gpu.pages.View();
        inputs.sectionCount = SkinSections;
        inputs.boneCount = SkinBones;
        inputs.scene = scene.View();
        inputs.skin = skin.View();
        inputs.view = &view;
        inputs.visible = visible.View();
        inputs.softwareClusters = static_cast<uint32>(choices.Size());
        return inputs;
    }

    void Look(float distance) {
        view = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        view.current.viewSize = SkinViewSize;
        view.previous.viewSize = SkinViewSize;
        Select();
    }

    void Draw() {
        REQUIRE(pixels.TryResize(static_cast<usize>(SkinViewSize.x) *
                                 static_cast<usize>(SkinViewSize.y)));
        REQUIRE(DrawPolyteReference(RasterInputs(), allocator, pixels.View()));
    }

    bool Matches() const {
        const auto compared = ComparePolyteRaster(RasterInputs(), allocator, pixels.View());
        return compared && compared.Value().IsMatch();
    }

    // 자리 place의 cluster를 visit(page, cluster)로 넘긴다.
    template <typename Visit>
    void Cluster(uint32 place, const Visit& visit) const {
        const usize start = usize{place >> polyte_layout::PolytePlaceUnitShift} *
                            polyte_layout::PolyteRootPageWords;
        const usize length =
            math::Min(gpu.pages.Size() - start, usize{polyte_layout::PolyteStreamingPageWords});
        const auto page =
            PolytePageView::Open(gpu.pages.View().Slice(start, length), SkinSections, SkinBones);
        REQUIRE(page);
        visit(page.Value(), page.Value().Cluster(place & polyte_layout::PolytePlaceClusterBits));
    }

    Allocator& allocator;
    StreamedMesh mesh;
    PageSource source;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<shader::ShaderFloat4> scene;
    Array<shader::ShaderFloat4> skin;
    Array<PolyteCullChoice> choices;
    Array<uint32> visible;
    Array<uint64> pixels;
    PolyteCullCandidate candidate;
    PolyteCullView view;
};

bool Contains(const Box& box, const Vec3d& at) noexcept {
    constexpr double Slack = 1.0e-3;
    const Vec3d away = at - box.center;
    return math::Abs(away.x) <= box.extent.x + Slack && math::Abs(away.y) <= box.extent.y + Slack &&
           math::Abs(away.z) <= box.extent.z + Slack;
}

constexpr Joint Joints[] = {{0.0, 0.0, 1.0, Vec3d(0.0, 0.0, 0.0)},
                            {6.0, 0.0, 1.0, Vec3d(0.0, 0.0, 0.0)},
                            {-4.0, 9.0, 1.02, Vec3d(30.0, -20.0, 10.0)},
                            {0.0, 20.0, 0.97, Vec3d(0.0, 0.0, 0.0)}};

} // namespace

// 옮긴 정점은 옮긴 cluster 상자 안에 있고, 모서리는 상자가 말한 길이를 넘지 않는다.
TEST(PolyteSkin_PosedVerticesStayInTheirBoxes) {
    SystemAllocator allocator;
    for (const uint32 influences : {1u, 4u}) {
        SkinScene scene(allocator, influences);
        // 가까이 볼수록 고운 단계다. 세 거리에서 여러 단계의 cluster를 본다.
        for (const float distance : {300.0f, 2000.0f, 20000.0f}) {
            for (const Joint& joint : Joints) {
                scene.Pose(joint);
                scene.candidate.row = polyte_layout::PolyteAlwaysVisible;
                scene.Look(distance);
                REQUIRE(!scene.choices.IsEmpty());
                const auto pose = SkinPose::Open(scene.scene.Data(), scene.skin.View());
                REQUIRE(pose && pose.Value().Moves() && pose.Value().BoneCount() == SkinBones);
                const Box whole{Vec3d(0.0, 0.0, 0.0), Vec3d(600.0, 600.0, 600.0)};
                uint32 outside = 0;
                uint32 longEdges = 0;
                for (const PolyteCullChoice& choice : scene.choices) {
                    scene.Cluster(choice.cluster, [&](const PolytePageView& page,
                                                      const PolytePageCluster& cluster) {
                        const auto posed = pose.Value().Move(
                            Box{Vec3d(cluster.boxCenter), Vec3d(cluster.boxExtent)}, whole,
                            cluster.boneCount,
                            [&](uint32 index) noexcept { return page.Bone(cluster, index); });
                        REQUIRE(posed);
                        // 적힌 길이는 정점을 위치 격자에 맞추기 전의 것이다. 양 끝이 축마다 간격의
                        // 반까지 움직이므로 모서리는 격자 칸의 대각선만큼까지 길어질 수 있다.
                        const double spacing = platform::PlatformMath::Pow(
                            2.0, -static_cast<double>(cluster.positionPrecision));
                        const double rounding = math::Sqrt(3.0) * spacing;
                        const double longest =
                            (cluster.edgeLength + rounding) * posed.Value().stretch +
                            2.0 * posed.Value().spread + 1.0e-2;
                        for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
                            uint32 vertices[3] = {};
                            page.Triangle(cluster, triangle, vertices);
                            Vec3d corners[3];
                            for (uint32 corner = 0; corner < 3; ++corner) {
                                const auto at =
                                    pose.Value().Position(page, cluster, vertices[corner]);
                                REQUIRE(at);
                                corners[corner] = at.Value();
                                outside += Contains(posed.Value().box, at.Value()) ? 0u : 1u;
                            }

                            for (uint32 corner = 0; corner < 3; ++corner) {
                                const Vec3d edge = corners[(corner + 1) % 3] - corners[corner];
                                longEdges += edge.Length() > longest * 1.001 ? 1u : 0u;
                            }
                        }
                    });
                }

                CHECK(outside == 0);
                CHECK(longEdges == 0);
            }
        }
    }
}

// 화면에 정점이 보이는 cluster는 계층을 내려오는 동안 빠지지 않는다. 보이지 않는 것은 빠진다.
TEST(PolyteSkin_CullingKeepsEveryVisibleCluster) {
    SystemAllocator allocator;
    SkinScene scene(allocator, 4);
    bool dropped = false;
    for (const Joint& joint : Joints) {
        scene.Pose(joint);
        // 구의 반만 보이게 옆으로 비킨다.
        scene.candidate.row = 0;
        scene.view = MakeCullView(Vec3(-150.0f, 180.0f, 60.0f));
        scene.Select();
        Array<uint32> kept(allocator);
        for (const PolyteCullChoice& choice : scene.choices) {
            REQUIRE(kept.TryPushBack(choice.cluster));
        }

        scene.candidate.row = polyte_layout::PolyteAlwaysVisible;
        scene.Select();
        dropped = dropped || kept.Size() < scene.choices.Size();
        const auto pose = SkinPose::Open(scene.scene.Data(), scene.skin.View());
        REQUIRE(pose);
        const auto transform = polyte_reference::LoadTransform(scene.scene.Data());
        uint32 missing = 0;
        for (const PolyteCullChoice& choice : scene.choices) {
            bool inside = false;
            scene.Cluster(choice.cluster, [&](const PolytePageView& page,
                                              const PolytePageCluster& cluster) {
                for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                    const auto at = pose.Value().Position(page, cluster, vertex);
                    REQUIRE(at);
                    const auto clip = polyte_reference::ToClip(
                        scene.view.current,
                        polyte_reference::Translate(transform, scene.view.current, at.Value()));
                    inside = inside || (clip.w > CullNearPlane * 1.001 &&
                                        math::Abs(clip.x) < clip.w && math::Abs(clip.y) < clip.w);
                }
            });
            bool found = false;
            for (const uint32 cluster : kept) {
                found = found || cluster == choice.cluster;
            }

            missing += inside && !found ? 1u : 0u;
        }

        CHECK(missing == 0);
    }

    CHECK(dropped);
}

// 모든 본이 같이 움직이면 인스턴스를 움직인 것과 같은 그림이다. 본이 없는 자료면 bind pose다.
TEST(PolyteSkin_RasterReferenceFollowsTheBones) {
    SystemAllocator allocator;
    SkinScene scene(allocator, 4);
    scene.Look(500.0f);
    scene.Draw();
    CHECK(scene.Matches());
    // 단위 행렬과 skin 머리가 0인 자료는 같은 그림이다.
    const shader::ShaderFloat4 header = scene.skin[0];
    scene.skin[0] = shader::ShaderFloat4{};
    CHECK(scene.Matches());
    scene.skin[0] = header;

    scene.Pose(Joint{0.0, 0.0, 1.0, Vec3d(0.0, 0.0, 40.0)});
    CHECK(!scene.Matches());
    scene.Look(500.0f);
    scene.Draw();
    scene.Pose(Joint{});
    scene.scene[GpuSceneCurrentMatrixFloat4 + 2].w = 40.0f;
    CHECK(scene.Matches());
}

// 본 목록이 없는 칸은 인스턴스 상자로 보고 하드웨어로 그린다.
TEST(PolyteSkin_MissingBoneListsUseTheInstanceBox) {
    SystemAllocator allocator;
    SkinScene scene(allocator, 4);
    const auto pose = SkinPose::Open(scene.scene.Data(), scene.skin.View());
    REQUIRE(pose);
    const Box box{Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0)};
    const Box whole{Vec3d(0.0, 0.0, 0.0), Vec3d(600.0, 600.0, 600.0)};
    const auto noBone = [](uint32) noexcept { return 0u; };
    const auto unknown = pose.Value().Move(box, whole, 0, noBone);
    REQUIRE(unknown);
    CHECK(unknown.Value().box.extent.x == 600.0 && unknown.Value().spread > 1.0e20);
    // 움직이지 않는 물체의 상자는 그대로다.
    const auto rigid = SkinPose{}.Move(box, whole, 0, noBone);
    REQUIRE(rigid);
    CHECK(rigid.Value().box.extent.x == 4.0 && rigid.Value().spread == 0.0);

    // 자료 밖을 가리키는 번호는 오류다.
    const auto outside = [](uint32) noexcept { return SkinBones; };
    CHECK(pose.Value().Move(box, whole, 1, outside).Error() == ErrorCode::CorruptData);
    scene.scene[GpuSceneBoundsPadFloat4].y = 100000.0f;
    CHECK(SkinPose::Open(scene.scene.Data(), scene.skin.View()).Error() == ErrorCode::CorruptData);
    CHECK(SelectPolyteClusters(scene.CullInputs(), scene.choices).Error() ==
          ErrorCode::CorruptData);
}

} // namespace polyte_skin_cull_tests_file
