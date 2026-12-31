#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <PolyteData/PolyteAttachmentTable.h>
#include <PolyteData/PolytePageView.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/PolyteRasterReference.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <Shared/PolyteLayout.h>
#include <TestSupport/Test.h>

#include "../Private/PolyteAttachmentReference.h"
#include "../Private/PolyteSkinReference.h"
#include "PolyteCullTestScene.h"
#include "PolyteSceneBench.h"
#include "PolyteStreamingTestData.h"

// 조립 메시의 붙임 표와, 그것을 읽는 culling·래스터 기준의 시험이다(Docs/Design/Polyte 11.5절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_cull_test;

namespace polyte_attachment_tests_file {
namespace {

using polyte_reference::AttachmentReference;
using polyte_reference::Box;
using polyte_reference::SkinMatrix;
using polyte_reference::SkinnedBox;
using polyte_reference::SkinPose;
using polyte_test::PlacementShape;
using polyte_test::TestTree;

constexpr IntVec2 AttachmentViewSize{320, 180};
// 줄기, 가지, 카드는 섹션 하나이고 잎은 둘이다.
constexpr uint32 TreeSections = 2;

// 고른 것을 그리는 목록의 항목으로 적는다.
void WriteItems(const Array<PolyteCullChoice>& choices, Array<uint32>& items) {
    items.Clear();
    REQUIRE(items.TryResize(choices.Size() * polyte_layout::PolyteItemWords));
    for (usize index = 0; index < choices.Size(); ++index) {
        uint32* const item = &items[index * polyte_layout::PolyteItemWords];
        item[0] = choices[index].row;
        item[1] = choices[index].cluster;
        item[2] = choices[index].view | choices[index].attachment
                                            << polyte_layout::PolyteItemAttachmentShift;
    }
}

// 돌리거나 늘리지 않은 인스턴스를 원점에 둔다.
void AppendPlainInstance(Array<shader::ShaderFloat4>& scene, uint32 row, uint32 attachments) {
    const usize first = scene.Size();
    AppendCullInstance(scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    shader::ShaderFloat4* const entry = &scene[first];
    entry[GpuSceneCurrentMatrixFloat4] = shader::ShaderFloat4{1.0f, 0.0f, 0.0f, 0.0f};
    entry[GpuSceneCurrentMatrixFloat4 + 1] = shader::ShaderFloat4{0.0f, 1.0f, 0.0f, 0.0f};
    entry[GpuSceneBoundsExtentFloat4] = shader::ShaderFloat4{900.0f, 900.0f, 900.0f, 0.0f};
    entry[GpuSceneWorldOffsetFloat4].z = static_cast<float>(row + 1);
    entry[GpuSceneBoundsPadFloat4].z = static_cast<float>(attachments);
}

// 인스턴스의 행렬을 붙임의 변환으로 바꾼다.
void PlaceInstance(shader::ShaderFloat4* entry, const PolyteAttachmentTransform& transform) {
    const Vec3 &x = transform.axisX, &y = transform.axisY, &z = transform.axisZ,
               &at = transform.origin;
    entry[GpuSceneCurrentMatrixFloat4] = shader::ShaderFloat4{x.x, y.x, z.x, at.x};
    entry[GpuSceneCurrentMatrixFloat4 + 1] = shader::ShaderFloat4{x.y, y.y, z.y, at.y};
    entry[GpuSceneCurrentMatrixFloat4 + 2] = shader::ShaderFloat4{x.z, y.z, z.z, at.z};
    entry[GpuSceneCurrentPositionFloat4].w =
        PolyteAttachmentDeterminant(transform) < 0.0
            ? static_cast<float>(GpuSceneInstanceFlagNegativeDeterminant)
            : 0.0f;
}

// 본이 없거나(bones = 0) 움직이는 나무 하나와 그 GPU 사본이다. 다른 조립 메시 뒤에 올려 표와
// 노드의 번호가 0에서 시작하지 않는다.
struct TreeScene {
    TreeScene(Allocator& allocatorIn, uint32 count, PlacementShape shape, bool skinned = false,
              bool loadAll = true)
        : allocator(allocatorIn), tree(allocatorIn), mesh(allocatorIn), other(allocatorIn),
          source(allocatorIn, mesh), otherSource(allocatorIn, other), streaming(allocatorIn),
          gpu(allocatorIn), scene(allocatorIn), skin(allocatorIn), choices(allocatorIn),
          visible(allocatorIn), pixels(allocatorIn) {
        tree.Fill(count, shape, 31);
        if (skinned) {
            tree.FollowBones(4, 5);
            bones = tree.skin.boneCount;
        }

        mesh.Build(tree, TreeSections);
        TestTree small(allocator);
        small.FillSmall(3);
        other.Build(small, TreeSections);
        streaming.SetLoadAll(loadAll);
        streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
        REQUIRE(streaming.Track(4, other.Desc(&otherSource)));
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        Step();
        AppendPlainInstance(scene, streaming.RowOf(0), streaming.AttachmentsOf(streaming.RowOf(0)));
        Pose(0.0);
        view = MakeView(1200.0f);
    }

    // streaming은 사라질 때 걸린 읽기를 기다린다. 소스가 쌓아 둔 것을 먼저 끝낸다.
    ~TreeScene() {
        source.CompleteAll();
        otherSource.CompleteAll();
    }

    static PolyteCullView MakeView(float distance) {
        PolyteCullView result = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        result.current.viewSize = AttachmentViewSize;
        result.previous.viewSize = AttachmentViewSize;
        return result;
    }

    void Step() {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    }

    void Finish() {
        for (uint32 round = 0; round < mesh.PageCount() + 2; ++round) {
            source.CompleteAll();
            otherSource.CompleteAll();
            Step();
        }
    }

    // 본마다 다르게 돌리고 옮긴다. 0이면 bind pose다.
    void Pose(double amount) {
        if (bones == 0) {
            return;
        }

        scene[GpuSceneBoundsPadFloat4].y = 1.0f;
        REQUIRE(skin.TryResize(1 + usize{bones} * SkinRecordBoneElements));
        skin[0] = shader::ShaderFloat4{1.0f, 1.0f, static_cast<float>(bones), SkinNoMorph};
        for (uint32 bone = 0; bone < bones; ++bone) {
            const double turn = amount * (3.0 + bone % 7);
            const Mat4d matrix =
                MakeRotation(Rotator<double>(turn, -turn * 0.5, turn * 2.0).ToQuaternion()) *
                Mat4d::Translation(Vec3d(4.0, -3.0 * (bone % 3), 5.0) * amount);
            for (uint32 column = 0; column < SkinRecordBoneElements; ++column) {
                skin[1 + usize{bone} * SkinRecordBoneElements + column] =
                    shader::ShaderFloat4{static_cast<float>(matrix.At(0, column)),
                                         static_cast<float>(matrix.At(1, column)),
                                         static_cast<float>(matrix.At(2, column)),
                                         static_cast<float>(matrix.At(3, column))};
            }
        }
    }

    PolyteCullReferenceInputs CullInputs() const {
        PolyteCullReferenceInputs inputs;
        inputs.tables.pages = gpu.pages.View();
        inputs.tables.hierarchy = gpu.hierarchy.View();
        inputs.tables.meshes = gpu.rows.View();
        inputs.tables.leaves = gpu.leaves.View();
        inputs.tables.attachments = gpu.attachments.View();
        inputs.scene = scene.View();
        inputs.skin = skin.View();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        inputs.views = Span<const PolyteCullView>(&view, 1);
        inputs.settings = settings;
        return inputs;
    }

    void Select() {
        choices.Clear();
        REQUIRE(SelectPolyteClusters(CullInputs(), choices));
        WriteItems(choices, visible);
    }

    // 화면 밖의 것도 모두 고른다.
    void SelectAll() {
        candidate.row = polyte_layout::PolyteAlwaysVisible;
        Select();
        candidate.row = 0;
    }

    // 고른 것이 나무를 빈틈없이 한 번씩 덮는지 보고 그 수를 준다.
    uint32 CheckCover() {
        SelectAll();
        CHECK(!choices.IsEmpty());
        polyte_test::EncodedCover cover(allocator);
        cover.Build(mesh.encoded, mesh.sections);
        MirrorPages pages(gpu, mesh);
        for (const PolyteCullChoice& choice : choices) {
            CHECK(choice.chosen == PolyteCullAnswer::Yes);
            cover.Draw(pages.PageOf(choice.cluster >> polyte_layout::PolytePlaceUnitShift),
                       choice.cluster & polyte_layout::PolytePlaceClusterBits,
                       choice.attachment == 0 ? PolyteNoAttachment : choice.attachment - 1);
        }

        return cover.CheckAndClear();
    }

    PolyteRasterReferenceInputs RasterInputs() const {
        PolyteRasterReferenceInputs inputs;
        inputs.pages = gpu.pages.View();
        inputs.sectionCount = TreeSections;
        inputs.boneCount = bones;
        inputs.assembly = true;
        inputs.scene = scene.View();
        inputs.skin = skin.View();
        inputs.attachments = gpu.attachments.View();
        inputs.view = &view;
        inputs.visible = visible.View();
        inputs.softwareClusters =
            static_cast<uint32>(visible.Size() / polyte_layout::PolyteItemWords);
        return inputs;
    }

    void Draw() {
        REQUIRE(pixels.TryResize(static_cast<usize>(AttachmentViewSize.x) *
                                 static_cast<usize>(AttachmentViewSize.y)));
        REQUIRE(DrawPolyteReference(RasterInputs(), allocator, pixels.View()));
    }

    bool Matches() const {
        const auto compared = ComparePolyteRaster(RasterInputs(), allocator, pixels.View());
        return compared && compared.Value().IsMatch();
    }

    Allocator& allocator;
    TestTree tree;
    StreamedMesh mesh;
    StreamedMesh other;
    PageSource source;
    PageSource otherSource;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<shader::ShaderFloat4> scene;
    Array<shader::ShaderFloat4> skin;
    Array<PolyteCullChoice> choices;
    Array<uint32> visible;
    Array<uint64> pixels;
    PolyteCullCandidate candidate;
    PolyteCullView view;
    PolyteSettings settings;
    uint32 bones = 0;
};

// 표의 word가 GPU 사본의 first번째 float4부터 그대로 있는가다.
bool HoldsTable(const GpuMirror& gpu, uint32 first, const StreamedMesh& mesh) noexcept {
    const Span<const uint32> words = mesh.encoded.attachmentWords.View();
    return (usize{first} * sizeof(shader::ShaderFloat4) + words.Size() * sizeof(uint32) <=
            gpu.attachments.Size() * sizeof(shader::ShaderFloat4)) &&
           platform::MemoryEquals(gpu.attachments.Data() + first, words.Data(),
                                  words.Size() * sizeof(uint32));
}

float DistanceOf(uint64 pixel) noexcept {
    const float depth = platform::BitCast<float>(static_cast<uint32>(pixel >> 32));
    return depth > 0.0f ? CullNearPlane / depth : 0.0f;
}

} // namespace

// 메시마다 표 하나가 바뀐 구간만으로 올라가고, 놓은 자리는 다시 쓴다.
TEST(PolyteStreaming_KeepsTheAttachmentTables) {
    SystemAllocator allocator;
    TestTree first(allocator);
    first.FillSmall(3);
    TestTree second(allocator);
    second.FillSmall(9);
    second.FollowBones(2, 2);
    StreamedMesh meshes[2] = {StreamedMesh(allocator), StreamedMesh(allocator)};
    meshes[0].Build(first, TreeSections);
    meshes[1].Build(second, TreeSections);
    REQUIRE(meshes[1].encoded.attachmentWords.Size() > meshes[0].encoded.attachmentWords.Size());
    StreamedMesh plain(allocator);
    BuildSphere(plain, 8);
    PageSource sources[3] = {PageSource(allocator, meshes[0]), PageSource(allocator, meshes[1]),
                             PageSource(allocator, plain)};
    PolytePageStreaming streaming(allocator);
    streaming.SetCapacity(PlentyOfSlots, PlentyOfSlots);
    GpuMirror gpu(allocator);
    const auto step = [&]() {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    };
    const auto tableOf = [&](uint32 mesh) {
        return streaming.AttachmentsOf(streaming.RowOf(mesh));
    };

    // 조립 메시가 아니면 자리도 표도 없다.
    REQUIRE(streaming.Track(2, plain.Desc(&sources[2])));
    step();
    CHECK(tableOf(2) == 0 && streaming.Attachments().IsEmpty());
    CHECK(streaming.AttachmentsOf(NoPolyteMesh) == 0);

    REQUIRE(streaming.Track(0, meshes[0].Desc(&sources[0])));
    step();
    REQUIRE(streaming.Track(1, meshes[1].Desc(&sources[1])));
    step();
    const uint32 places[2] = {tableOf(0), tableOf(1)};
    REQUIRE(places[0] != 0 && places[1] != 0 && places[0] != places[1]);
    CHECK(HoldsTable(gpu, places[0] - 1, meshes[0]));
    CHECK(HoldsTable(gpu, places[1] - 1, meshes[1]));

    // 바뀌지 않으면 올릴 것도 없다. 자리는 그대로다.
    REQUIRE(streaming.Update());
    CHECK(streaming.DirtyAttachments().IsEmpty());
    streaming.Reset();
    CHECK(tableOf(0) == places[0] && tableOf(1) == places[1]);
    GpuMirror fresh(allocator);
    REQUIRE(streaming.Update());
    fresh.Upload(streaming, true);
    CHECK(HoldsTable(fresh, places[0] - 1, meshes[0]));
    CHECK(HoldsTable(fresh, places[1] - 1, meshes[1]));

    // 앞의 것을 놓고 다시 넣으면 그 자리에 들어가고 뒤의 표는 건드리지 않는다.
    const usize size = streaming.Attachments().Size();
    const uint32 row = streaming.RowOf(0);
    streaming.Untrack(0);
    CHECK(streaming.AttachmentsOf(row) == 0);
    step();
    REQUIRE(streaming.Track(7, meshes[0].Desc(&sources[0])));
    step();
    CHECK(tableOf(7) == places[0]);
    CHECK(streaming.Attachments().Size() == size);
    CHECK(HoldsTable(gpu, places[0] - 1, meshes[0]));
    CHECK(HoldsTable(gpu, places[1] - 1, meshes[1]));
}

// 장면의 인스턴스가 메시의 표를 가리킨다. 인스턴스 묶음의 자리도 같다.
TEST(GpuScene_PointsAtTheAttachmentTable) {
    polyte_scene_test::PolyteSceneBench bench;
    REQUIRE(bench.ready);
    constexpr uint32 Table = 4097;
    bench.meshes.SetPolyteRow(renderer_test::BoxMeshId(), bench.PolyteRow(), Table);
    const auto uploadedAt = [&](uint32 row) {
        for (const GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
            if (row >= range.firstRow && row < range.firstRow + range.rowCount) {
                const usize entry =
                    range.firstFloat4 + usize{row - range.firstRow} * GpuSceneInstanceFloat4Count;
                return bench.gpu.UploadData()[entry + GpuSceneBoundsPadFloat4].z;
            }
        }

        return -1.0f;
    };
    REQUIRE(bench.Add(0, renderer_test::DrawMaterialId));
    CHECK(uploadedAt(bench.gpu.GpuRowOf(0)) == static_cast<float>(Table));
    // 조립 메시가 아닌 메시다.
    REQUIRE(bench.Add(1, renderer_test::DrawMaterialId, renderer_test::PlainInstanceFlags, 1));
    CHECK(uploadedAt(bench.gpu.GpuRowOf(1)) == 0.0f);
    REQUIRE(bench.AddGroup(2, renderer_test::DrawMaterialId, 3, 50.0));
    for (uint32 slot = 0; slot < 3; ++slot) {
        CHECK(uploadedAt(bench.SlotRow(2, slot)) == static_cast<float>(Table));
    }
}

// page가 하나씩 올라오는 동안에도, 어느 거리에서도 고른 것이 나무를 한 번씩 덮는다.
TEST(PolyteAttachment_CullingCoversTheAssembly) {
    SystemAllocator allocator;
    for (const PlacementShape shape : {PlacementShape::Rotated, PlacementShape::Any}) {
        TreeScene scene(allocator, 12, shape);
        constexpr float Distances[] = {350.0f, 1200.0f, 5000.0f, 40000.0f, 1.0e6f};
        while (!scene.source.pending.IsEmpty()) {
            scene.view = TreeScene::MakeView(700.0f);
            (void)scene.CheckCover();
            scene.source.Complete(0);
            scene.Step();
        }

        scene.Finish();
        uint32 most = 0;
        uint32 least = NumericLimits<uint32>::Max();
        uint32 attached = 0;
        for (const float distance : Distances) {
            scene.view = TreeScene::MakeView(distance);
            const uint32 count = scene.CheckCover();
            most = math::Max(most, count);
            least = math::Min(least, count);
            for (const PolyteCullChoice& choice : scene.choices) {
                attached += choice.attachment != 0 ? 1u : 0u;
            }
        }

        CHECK(attached != 0);
        // 멀리서는 붙임을 모두 합친 한두 개만 남는다.
        CHECK(least <= 4 && most > 100);
    }
}

// 보는 데 필요한 page만 불러도 모두 불렀을 때와 같은 것을 고른다. 문의 page도 요청한다.
TEST(PolyteAttachment_RequestsWhatTheViewNeeds) {
    SystemAllocator allocator;
    TreeScene all(allocator, 40, PlacementShape::Any);
    all.Finish();
    uint32 loaded[2] = {};
    constexpr float Distances[2] = {30000.0f, 600.0f};
    for (uint32 index = 0; index < 2; ++index) {
        TreeScene scene(allocator, 40, PlacementShape::Any, false, false);
        scene.view = all.view = TreeScene::MakeView(Distances[index]);
        for (uint32 step = 0; step < 24; ++step) {
            Array<PolyteCullAnswer> answers(allocator);
            REQUIRE(answers.TryResize(scene.streaming.RequestCount()));
            scene.candidate.row = polyte_layout::PolyteAlwaysVisible;
            REQUIRE(SelectPolytePageRequests(scene.CullInputs(), answers));
            scene.candidate.row = 0;
            Array<uint32> words(allocator);
            REQUIRE(words.TryResize(answers.Size()));
            for (usize request = 0; request < words.Size(); ++request) {
                CHECK(answers[request] != PolyteCullAnswer::Maybe);
                words[request] = answers[request] == PolyteCullAnswer::Yes ? 1u : 0u;
            }

            REQUIRE(scene.streaming.SetRequests(words.View()));
            scene.Step();
            scene.source.CompleteAll();
            scene.Step();
        }

        loaded[index] = scene.streaming.Stats().streamingPages;
        CHECK(scene.CheckCover() == all.CheckCover());
    }

    CHECK(loaded[0] < loaded[1]);
}

// 화면에 정점이 보이는 (cluster, 붙임)은 빠지지 않는다. 옮긴 정점은 옮긴 상자 안에 있고 모서리는
// 상자가 말한 길이를 넘지 않는다. 본이 움직여도 같다.
TEST(PolyteAttachment_CullingKeepsEveryVisibleCluster) {
    SystemAllocator allocator;
    for (const bool skinned : {false, true}) {
        TreeScene scene(allocator, 12, PlacementShape::Any, skinned);
        scene.Finish();
        bool dropped = false;
        for (const double amount : {0.0, 1.0, 4.0}) {
            scene.Pose(amount);
            // 나무의 반쯤만 보이게 옆으로 비킨다.
            scene.view = MakeCullView(Vec3(-300.0f, 260.0f, 80.0f));
            scene.Select();
            Array<PolyteCullChoice> kept(allocator);
            for (const PolyteCullChoice& choice : scene.choices) {
                REQUIRE(kept.TryPushBack(choice));
            }

            scene.SelectAll();
            dropped = dropped || kept.Size() < scene.choices.Size();
            const shader::ShaderFloat4* const entry = scene.scene.Data();
            const auto pose = SkinPose::Open(entry, scene.skin.View());
            REQUIRE(pose);
            const auto transform = polyte_reference::LoadTransform(entry);
            const Box whole{Vec3d(0.0, 0.0, 0.0), Vec3d::Splat(900.0)};
            uint32 missing = 0;
            uint32 outside = 0;
            uint32 longEdges = 0;
            for (const PolyteCullChoice& choice : scene.choices) {
                const usize start = usize{choice.cluster >> polyte_layout::PolytePlaceUnitShift} *
                                    polyte_layout::PolyteRootPageWords;
                const auto opened = PolytePageView::Open(
                    scene.gpu.pages.View().Slice(
                        start, math::Min(scene.gpu.pages.Size() - start,
                                         usize{polyte_layout::PolyteStreamingPageWords})),
                    TreeSections, scene.bones, true);
                REQUIRE(opened);
                const PolytePageView& page = opened.Value();
                const PolytePageCluster cluster =
                    page.Cluster(choice.cluster & polyte_layout::PolytePlaceClusterBits);
                const auto attachment = AttachmentReference::Open(
                    entry, scene.gpu.attachments.View(), choice.attachment);
                REQUIRE(attachment);
                const bool placed = attachment.Value().IsPlaced();
                const auto matrix = attachment.Value().Posed(pose.Value());
                const Box bind{Vec3d(cluster.boxCenter), Vec3d(cluster.boxExtent)};
                const auto box = placed ? attachment.Value().Move(bind, pose.Value())
                                        : pose.Value().Move(bind, whole, cluster.boneCount,
                                                            [&](uint32 index) noexcept {
                                                                return page.Bone(cluster, index);
                                                            });
                REQUIRE(matrix && box);
                Array<Vec3d> vertices(allocator);
                bool inside = false;
                for (uint32 vertex = 0; vertex < cluster.vertexCount; ++vertex) {
                    const auto bent = pose.Value().Position(page, cluster, vertex);
                    REQUIRE(bent);
                    const Vec3d at =
                        placed ? matrix.Value().Point(Vec3d(page.Position(cluster, vertex)))
                               : bent.Value();
                    REQUIRE(vertices.TryPushBack(at));
                    const Vec3d away = at - box.Value().box.center;
                    const Vec3d& reach = box.Value().box.extent;
                    outside += math::Abs(away.x) > reach.x + 1.0e-3 ||
                                       math::Abs(away.y) > reach.y + 1.0e-3 ||
                                       math::Abs(away.z) > reach.z + 1.0e-3
                                   ? 1u
                                   : 0u;
                    const auto clip = polyte_reference::ToClip(
                        scene.view.current,
                        polyte_reference::Translate(transform, scene.view.current, at));
                    inside = inside || (clip.w > CullNearPlane * 1.001 &&
                                        math::Abs(clip.x) < clip.w && math::Abs(clip.y) < clip.w);
                }

                // 적힌 길이는 정점을 위치 격자에 맞추기 전의 것이다. 모서리는 격자 칸의
                // 대각선만큼까지 길어질 수 있다.
                const double spacing = platform::PlatformMath::Pow(
                    2.0, -static_cast<double>(cluster.positionPrecision));
                const double longest =
                    ((cluster.edgeLength + math::Sqrt(3.0) * spacing) * box.Value().stretch +
                     2.0 * box.Value().spread) *
                        1.001 +
                    1.0e-2;
                for (uint32 triangle = 0; triangle < cluster.triangleCount; ++triangle) {
                    uint32 corners[3] = {};
                    page.Triangle(cluster, triangle, corners);
                    for (uint32 corner = 0; corner < 3; ++corner) {
                        const Vec3d edge =
                            vertices[corners[(corner + 1) % 3]] - vertices[corners[corner]];
                        longEdges += edge.Length() > longest ? 1u : 0u;
                    }
                }

                bool found = false;
                for (const PolyteCullChoice& other : kept) {
                    found = found || (other.cluster == choice.cluster &&
                                      other.attachment == choice.attachment);
                }

                missing += inside && !found ? 1u : 0u;
            }

            CHECK(missing == 0 && outside == 0 && longEdges == 0);
        }

        CHECK(dropped);
    }
}

// 붙임으로 놓은 것과 인스턴스를 그 변환으로 놓은 것이 같은 그림이다. 거울과 기울임도 같다.
TEST(PolyteAttachment_RasterMatchesAPlacedInstance) {
    SystemAllocator allocator;
    CullScene sphere(allocator);
    sphere.Finish();
    PolyteCullView view = TreeScene::MakeView(500.0f);
    AppendPlainInstance(sphere.scene, 0, 0);
    Array<PolyteCullChoice> choices(allocator);
    REQUIRE(SelectPolyteClusters(sphere.Inputs(view), choices));
    REQUIRE(!choices.IsEmpty());

    RandomStream random(12);
    for (const bool mirrored : {false, true}) {
        PolyteAttachmentRecord record;
        do {
            record.transform = polyte_test::RandomPlacement(random, 60.0f, PlacementShape::Any);
            record.transform.axisX = mirrored ? record.transform.axisX : -record.transform.axisX;
        } while (PolyteAttachmentDeterminant(record.transform) < 0.0 != mirrored);
        record.stretch = PolyteAttachmentStretch(record.transform);
        record.mirrored = mirrored;
        // 표는 다른 메시의 원소 다섯 뒤에서 시작하고, 이 붙임은 두 번째다.
        constexpr usize First = 5;
        uint32 words[PolyteAttachmentWords] = {};
        WritePolyteAttachment(record, words);
        Array<shader::ShaderFloat4> attachments(allocator);
        REQUIRE(attachments.TryResize(First + 2 * PolyteAttachmentRows));
        platform::MemoryCopy(&attachments[First + PolyteAttachmentRows], words, sizeof(words));

        for (PolyteCullChoice& choice : choices) {
            choice.attachment = 2;
        }

        Array<uint32> items(allocator);
        WriteItems(choices, items);
        PolyteRasterReferenceInputs inputs;
        inputs.pages = sphere.gpu.pages.View();
        inputs.sectionCount = TreeSections;
        inputs.scene = sphere.scene.View();
        inputs.attachments = attachments.View();
        inputs.view = &view;
        inputs.visible = items.View();
        inputs.softwareClusters = static_cast<uint32>(choices.Size());
        sphere.scene.Clear();
        AppendPlainInstance(sphere.scene, 0, First + 1);
        inputs.scene = sphere.scene.View();
        Array<uint64> attached(allocator);
        REQUIRE(attached.TryResize(static_cast<usize>(AttachmentViewSize.x) *
                                   static_cast<usize>(AttachmentViewSize.y)));
        REQUIRE(DrawPolyteReference(inputs, allocator, attached.View()));
        const auto self = ComparePolyteRaster(inputs, allocator, attached.View());
        CHECK(self && self.Value().IsMatch() && self.Value().covered > 500);

        // 같은 자리에 놓은 보통 인스턴스다.
        for (PolyteCullChoice& choice : choices) {
            choice.attachment = 0;
        }

        WriteItems(choices, items);
        PlaceInstance(sphere.scene.Data(), record.transform);
        inputs.visible = items.View();
        const auto same = ComparePolyteRaster(inputs, allocator, attached.View());
        CHECK(same && same.Value().IsMatch());

        // 표가 뒤집힘을 알리지 않으면 안쪽 면이 보인다.
        inputs.scene = sphere.scene.View();
        sphere.scene[GpuSceneCurrentPositionFloat4].w =
            mirrored ? 0.0f : static_cast<float>(GpuSceneInstanceFlagNegativeDeterminant);
        const auto wrong = ComparePolyteRaster(inputs, allocator, attached.View());
        CHECK(wrong && wrong.Value().wrongSurface > 0);
    }
}

// 조립한 나무와, 줄기와 부품을 따로 놓은 것이 같은 그림이다.
TEST(PolyteAttachment_DrawsTheTreeOfItsParts) {
    SystemAllocator allocator;
    TreeScene scene(allocator, 6, PlacementShape::Any);
    const polyte_test::TestMesh* const pieces[4] = {&scene.tree.branch, &scene.tree.leaves,
                                                    &scene.tree.card, &scene.tree.trunk};
    StreamedMesh meshes[4] = {StreamedMesh(allocator), StreamedMesh(allocator),
                              StreamedMesh(allocator), StreamedMesh(allocator)};
    PageSource sources[4] = {PageSource(allocator, meshes[0]), PageSource(allocator, meshes[1]),
                             PageSource(allocator, meshes[2]), PageSource(allocator, meshes[3])};
    for (uint32 piece = 0; piece < 4; ++piece) {
        meshes[piece].Build(*pieces[piece], TreeSections);
        REQUIRE(scene.streaming.Track(10 + piece, meshes[piece].Desc(&sources[piece])));
    }

    for (uint32 round = 0; round < 40; ++round) {
        for (PageSource& source : sources) {
            source.CompleteAll();
        }

        scene.source.CompleteAll();
        scene.otherSource.CompleteAll();
        scene.Step();
    }

    // 가장 자세한 단계를 고르게 한다.
    scene.settings.maxPixelsPerEdge = 1.0e-4f;
    scene.view = TreeScene::MakeView(700.0f);
    (void)scene.CheckCover();
    scene.Draw();
    CHECK(scene.Matches());
    Array<uint64> assembled(allocator);
    REQUIRE(assembled.TryAppend(scene.pixels.View()));

    Array<PolyteCullChoice> all(allocator);
    const auto add = [&](uint32 piece, const PolyteAttachmentTransform& transform) {
        const uint32 row = static_cast<uint32>(scene.scene.Size() / GpuSceneInstanceFloat4Count);
        AppendPlainInstance(scene.scene, scene.streaming.RowOf(10 + piece), 0);
        PlaceInstance(&scene.scene[usize{row} * GpuSceneInstanceFloat4Count], transform);
        PolyteCullCandidate candidate;
        candidate.row = row | polyte_layout::PolyteAlwaysVisible;
        PolyteCullReferenceInputs inputs = scene.CullInputs();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        REQUIRE(SelectPolyteClusters(inputs, all));
    };
    add(3, PolyteAttachmentTransform{});
    for (const PolyteAttachment& attachment : scene.tree.attachments) {
        add(attachment.part, attachment.transform);
    }

    WriteItems(all, scene.visible);
    scene.Draw();
    uint32 covered = 0;
    uint32 different = 0;
    for (usize pixel = 0; pixel < assembled.Size(); ++pixel) {
        const float expected = DistanceOf(scene.pixels[pixel]);
        const float drawn = DistanceOf(assembled[pixel]);
        covered += expected > 0.0f ? 1u : 0u;
        different += math::Abs(expected - drawn) > 1.0f ? 1u : 0u;
    }

    // 두 메시의 위치 격자가 달라 실루엣의 픽셀 몇은 갈린다.
    CHECK(covered > 4000);
    CHECK(different * 50 < covered);
}

// 붙임의 본은 놓은 다음에 섞는다. 본의 자료가 없으면 놓은 그대로다.
TEST(PolyteAttachment_BlendsItsBones) {
    SystemAllocator allocator;
    TreeScene scene(allocator, 6, PlacementShape::Any, true);
    const shader::ShaderFloat4* const entry = scene.scene.Data();
    scene.Pose(3.0);
    const auto pose = SkinPose::Open(entry, scene.skin.View());
    REQUIRE(pose);
    const Vec3d at(3.0, -7.0, 11.0);
    for (uint32 number = 0; number < scene.mesh.encoded.attachments.Size(); ++number) {
        const Span<const uint32> table = scene.mesh.encoded.attachmentWords.View();
        const PolyteAttachmentRecord record = ReadPolyteAttachment(
            table.Slice(usize{number} * PolyteAttachmentWords, PolyteAttachmentWords));
        const PolyteAttachmentTransform& transform = record.transform;
        const Vec3d placed = Vec3d(transform.axisX) * at.x + Vec3d(transform.axisY) * at.y +
                             Vec3d(transform.axisZ) * at.z + Vec3d(transform.origin);
        REQUIRE(record.influenceCount == 2);
        Vec3d expected(0.0, 0.0, 0.0);
        for (uint32 index = 0; index < record.influenceCount; ++index) {
            const PolyteAttachmentInfluence influence =
                ReadPolyteAttachmentInfluence(table, record, index);
            expected = expected + pose.Value().Bone(influence.bone).Point(placed) *
                                      static_cast<double>(influence.weight);
        }

        const auto reference =
            AttachmentReference::Open(entry, scene.gpu.attachments.View(), number + 1);
        REQUIRE(reference);
        CHECK(reference.Value().IsPlaced() && reference.Value().IsMirrored() == record.mirrored &&
              reference.Value().Stretch() == static_cast<double>(record.stretch));
        const auto moved = reference.Value().Posed(pose.Value());
        const auto still = reference.Value().Posed(SkinPose{});
        REQUIRE(moved && still);
        CHECK((moved.Value().Point(at) - expected).Length() < 1.0e-6);
        CHECK((expected - placed).Length() > 1.0);
        CHECK((still.Value().Point(at) - placed).Length() < 1.0e-9);
        CHECK((reference.Value().Point(at) - placed).Length() < 1.0e-9);
    }
}

// 표 밖을 가리키는 값은 오류다.
TEST(PolyteAttachment_RejectsWhatIsOutsideTheTables) {
    SystemAllocator allocator;
    TreeScene scene(allocator, 6, PlacementShape::Any, true);
    const auto open = [&](uint32 attachment) {
        return AttachmentReference::Open(scene.scene.Data(), scene.gpu.attachments.View(),
                                         attachment);
    };
    const auto none = open(0);
    REQUIRE(none);
    CHECK(!none.Value().IsPlaced() && !none.Value().IsMirrored() && none.Value().Stretch() == 1.0);
    CHECK(open(1));
    CHECK(open(60000).Error() == ErrorCode::CorruptData);

    // 영향이 표를 넘는다.
    const usize first = static_cast<usize>(scene.scene[GpuSceneBoundsPadFloat4].z) - 1;
    shader::ShaderFloat4& info =
        scene.gpu.attachments[first + polyte_layout::PolyteAttachmentInfoFloat4];
    const shader::ShaderFloat4 kept = info;
    info.z = 100000.0f;
    CHECK(open(1).Error() == ErrorCode::CorruptData);
    info = kept;

    // 본 번호가 자료의 본 수를 넘는다.
    scene.Pose(1.0);
    scene.skin[0].z = 1.0f;
    const auto pose = SkinPose::Open(scene.scene.Data(), scene.skin.View());
    REQUIRE(pose && open(1));
    CHECK(open(1).Value().Posed(pose.Value()).Error() == ErrorCode::CorruptData);
    CHECK(open(1).Value().Move(Box{}, pose.Value()).Error() == ErrorCode::CorruptData);

    // 표를 가리키지 않는 행에서는 붙임을 읽을 수 없다.
    scene.scene[GpuSceneBoundsPadFloat4] = shader::ShaderFloat4{};
    CHECK(open(1).Error() == ErrorCode::CorruptData);
    scene.view = TreeScene::MakeView(400.0f);
    scene.candidate.row = polyte_layout::PolyteAlwaysVisible;
    CHECK(SelectPolyteClusters(scene.CullInputs(), scene.choices).Error() ==
          ErrorCode::CorruptData);
}

} // namespace polyte_attachment_tests_file
