#include "PolyteSceneBench.h"
#include "PolyteStreamingTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <RenderData/RenderPolyteReport.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteVisibilityLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 렌더러가 Polyte 메시를 받고 GPU Scene에 적는 시험이다(Docs/Design/Polyte 1.3절과 4.1절).
using namespace rocks;
using namespace rocks::render;

namespace renderer_polyte_tests_file {

using polyte_scene_test::BuildPolyteSphere;
using polyte_scene_test::PolyteSceneBench;
using polyte_streaming_test::PageSource;
using polyte_streaming_test::StreamedMesh;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;
using renderer_test::TranslationOf;

constexpr RenderSceneId Scene{12, 1, 0};
constexpr uint32 FrameSlots = 2;

// 메시, 머티리얼, 플래그가 항목의 메시 행과 Masked 비트를 정한다(1.3절 1·3·5).
TEST(GpuScene_PolyteEntryFollowsTheConditions) {
    struct Case {
        uint32 mesh;
        RenderMaterialId material;
        uint32 extraFlags;
        bool drawn;
        bool masked;
    };

    const Case cases[] = {
        {0, renderer_test::DrawMaterialId, 0, true, false},
        {1, renderer_test::DrawMaterialId, 0, false, false},
        {0, renderer_test::DrawMaterialId, RenderInstanceNoPolyte, false, false},
        {0, PolyteSceneBench::MaskedId, 0, true, true},
        {0, PolyteSceneBench::MaskedId, RenderInstancePolyteForceMasked, true, false},
        {0, PolyteSceneBench::TranslucentId, 0, false, false},
        {0, PolyteSceneBench::SkyId, 0, false, false},
        {0, RenderMaterialId{}, 0, false, false}};
    for (const Case& value : cases) {
        PolyteSceneBench bench;
        REQUIRE(bench.ready);
        RenderInstanceAdd add = InstanceAddOf(
            0, TranslationOf(0.0), PlainInstanceFlags | value.extraFlags, BoxMeshId(value.mesh));
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&value.material, 1);
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        REQUIRE(bench.Apply(changes));
        REQUIRE(bench.gpu.UploadRanges().Size() == 1);
        const shader::ShaderFloat4* entry = bench.gpu.UploadData().Data();
        CHECK(entry[GpuSceneWorldOffsetFloat4].z ==
              (value.drawn ? static_cast<float>(bench.PolyteRow() + 1) : 0.0f));
        // 섹션 표의 첫 자리 + 1이다. 표는 섹션 상태 앞에 UV 밀도를 두므로 그만큼 뒤에서 시작한다.
        const PolyteSectionTable* sections = bench.Sections();
        REQUIRE(sections != nullptr);
        const uint32 sectionStart = sections->StartOf(0);
        CHECK(!value.drawn || sectionStart == 1u + polyte_layout::PolyteSectionDensityWords);
        CHECK(entry[GpuSceneWorldOffsetFloat4].w ==
              (value.drawn ? static_cast<float>(sectionStart) : 0.0f));
        const uint32 flags = static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w);
        CHECK(((flags & GpuSceneInstanceFlagPolyteMasked) != 0) == value.masked);
    }
}

// 머티리얼만 바뀌어도 그 행의 항목을 다시 적는다.
TEST(GpuScene_PolyteEntryFollowsMaterialChanges) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.UploadData()[GpuSceneWorldOffsetFloat4].z != 0.0f);
    bench.gpu.MarkUploaded();

    RenderMaterialAssignment assigned;
    assigned.instance = InstanceId(0);
    assigned.material = PolyteSceneBench::TranslucentId;
    SceneChangeList materials;
    materials.materialAssignments = Span<const RenderMaterialAssignment>(&assigned, 1);
    REQUIRE(bench.Apply(materials));
    REQUIRE(bench.gpu.UploadRanges().Size() == 1);
    CHECK(bench.gpu.UploadData()[GpuSceneWorldOffsetFloat4].z == 0.0f);
}

// Polyte 기술과, 삼각형이 없어진 섹션을 가진 메시의 계약이다.
TEST(RenderMeshTable_PolyteAndEmptySections) {
    SystemAllocator allocator;
    StreamedMesh polyte(allocator);
    BuildPolyteSphere(polyte);
    PageSource source(allocator, polyte);
    BoxMesh box(50.0);
    RenderMeshPolyteDesc desc = polyte.Desc(&source);
    RenderMeshDesc mesh = box.desc;
    mesh.polyte = &desc;
    CHECK(ValidateRenderMeshDesc(mesh));
    mesh.hasDynamicVertices = true;
    CHECK(ValidateRenderMeshDesc(mesh).Error() == ErrorCode::InvalidArgument);
    mesh.hasDynamicVertices = false;
    mesh.boneCount = 1;
    CHECK(ValidateRenderMeshDesc(mesh).Error() == ErrorCode::InvalidArgument);
    mesh.boneCount = 0;
    desc.sectionCount = 2;
    CHECK(ValidateRenderMeshDesc(mesh).Error() == ErrorCode::InvalidArgument);

    // 섹션 둘 가운데 하나는 비어도 되고, 모두 비면 안 된다.
    RenderMeshSection sections[] = {RenderMeshSection{0, 36}, RenderMeshSection{36, 0}};
    mesh.sections = sections;
    CHECK(ValidateRenderMeshDesc(mesh));
    sections[0].indexCount = 0;
    CHECK(ValidateRenderMeshDesc(mesh).Error() == ErrorCode::InvalidArgument);
    sections[0].indexCount = 35;
    CHECK(ValidateRenderMeshDesc(mesh).Error() == ErrorCode::InvalidArgument);
}

// 스킨 메시의 Polyte는 본 수가 메시와 같아야 하고, morph나 천과 함께 있을 수 없다(8.1절).
TEST(RenderMeshTable_SkinnedPolyte) {
    constexpr uint32 Bones = 6;
    SystemAllocator allocator;
    polyte_test::TestMesh sphere(allocator);
    polyte_test::MakeSphere(sphere, 24, 48, 1);
    polyte_test::TestSkin skin(allocator);
    skin.Fill(sphere, 4, Bones);
    StreamedMesh polyte(allocator);
    polyte.Build(sphere, 1, 1, &skin);
    PageSource source(allocator, polyte);
    const RenderMeshPolyteDesc desc = polyte.Desc(&source);
    CHECK(desc.counts.bones == Bones);
    renderer_test::SkinnedBoxMesh box(50.0, Bones);
    box.desc.polyte = &desc;
    CHECK(ValidateRenderMeshDesc(box.desc));

    RenderMeshDesc wrong = box.desc;
    wrong.boneCount = Bones + 1;
    CHECK(ValidateRenderMeshDesc(wrong).Error() == ErrorCode::InvalidArgument);

    // Polyte가 없으면 받는 morph 메시다. 거부하는 까닭이 Polyte뿐이도록 나머지 값을 모두 채운다.
    RenderMeshDesc morphed = box.desc;
    morphed.vertexCount = 24;
    morphed.morphTargetCount = 1;
    morphed.morphOffsets.buffer = RenderBufferRef{SlotHandle{4, 1}};
    morphed.morphEntries.buffer = RenderBufferRef{SlotHandle{5, 1}};
    CHECK(ValidateRenderMeshDesc(morphed).Error() == ErrorCode::InvalidArgument);
    morphed.polyte = nullptr;
    CHECK(ValidateRenderMeshDesc(morphed));
}

struct RendererBench {
    RendererBench() noexcept
        : scheduler(allocator), polyte(allocator), source(allocator, polyte), mesh(50.0),
          material(allocator, {}), renderer(allocator, RendererDesc{&scheduler, FrameSlots}) {
        BuildPolyteSphere(polyte);
        renderer.SetMaterialContext(&context.context);
        PolyteCaps caps;
        caps.supported = true;
        caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
        renderer.SetPolyteCaps(caps);
        ready = material.ready;
        desc = polyte.Desc(&source);
        mesh.desc.polyte = &desc;
    }

    // 렌더러의 소멸자는 진행 읽기의 complete를 기다린다.
    ~RendererBench() {
        source.CompleteAll();
    }

    bool Frame(const SceneChangeList& changes = {}) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    StreamedMesh polyte;
    PageSource source;
    BoxMesh mesh;
    TestMaterial material;
    RenderMeshPolyteDesc desc;
    Renderer renderer;
    bool ready = false;
};

// polyteOnly 가상 텍스처 볼륨은 설정과 장치가 Polyte를 그릴 수 있을 때만 쓴다. Polyte 메시가 없어도
// 고르고, 그 뒤에 온 볼륨 명령이 없어도 설정을 따라간다(Docs/Design/VirtualTexture 5.3절).
TEST(Renderer_PolyteOnlyVirtualTextureVolumes) {
    RendererBench bench;
    REQUIRE(bench.ready);
    RenderVirtualTextureVolumeAdd add;
    add.id = RenderVirtualTextureVolumeId{SlotHandle{0, 1}};
    add.desc.texture = RenderVirtualTextureId{AssetId{Guid{0x5654, 1}}};
    add.desc.order = 1;
    add.desc.polyteOnly = true;
    SceneChangeList changes;
    changes.virtualTextureVolumeAdds = Span<const RenderVirtualTextureVolumeAdd>(&add, 1);
    REQUIRE(bench.Frame(changes));
    const RenderScene* const scene = bench.renderer.FindScene(Scene);
    REQUIRE(scene != nullptr);
    const RenderVirtualTextureVolumeTable& volumes = scene->VirtualTextureVolumes();
    CHECK(!bench.renderer.Polyte().IsActive());
    CHECK(volumes.FindActive(add.desc.texture) != nullptr);

    PolyteSettings settings;
    settings.enabled = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(bench.Frame());
    CHECK(volumes.LiveCount() == 1 && volumes.FindActive(add.desc.texture) == nullptr);

    bench.renderer.Polyte().SetSettings(PolyteSettings{});
    REQUIRE(bench.Frame());
    CHECK(volumes.FindActive(add.desc.texture) != nullptr);

    bench.renderer.SetPolyteCaps(PolyteCaps{});
    REQUIRE(bench.Frame());
    CHECK(volumes.FindActive(add.desc.texture) == nullptr);
}

// 메시를 더하면 스트리밍이 받고, 지우면 소스를 놓는다.
TEST(Renderer_PolyteMeshLifetime) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const RenderMeshAdd adds[] = {{BoxMeshId(3), bench.mesh.desc}};
    SceneChangeList changes;
    changes.meshAdds = adds;
    REQUIRE(bench.Frame(changes));
    RendererPolyte& polyte = bench.renderer.Polyte();
    CHECK(polyte.IsActive() && polyte.RowOf(3) != NoPolyteMesh);
    CHECK(polyte.Streaming().IsReady(polyte.RowOf(3)));
    CHECK(!polyte.Streaming().Uploads().IsEmpty());
    const RenderMesh* mesh = bench.renderer.Meshes().Find(BoxMeshId(3));
    REQUIRE(mesh != nullptr);
    CHECK(mesh->polyteRow == polyte.RowOf(3));

    const RenderMeshId removed[] = {BoxMeshId(3)};
    SceneChangeList removal;
    removal.meshRemoves = removed;
    REQUIRE(bench.Frame(removal));
    CHECK(polyte.RowOf(3) == NoPolyteMesh && !polyte.IsActive());
    bench.source.CompleteAll();
    REQUIRE(bench.Frame());
    CHECK(bench.source.releases == 1);
}

// 거부한 추가의 소스는 한 번 놓고, 먼저 있던 메시는 그대로다.
TEST(Renderer_RejectedPolyteMeshesReleaseTheSource) {
    RendererBench bench;
    REQUIRE(bench.ready);
    const RenderMeshAdd first[] = {{BoxMeshId(), bench.mesh.desc}};
    SceneChangeList changes;
    changes.meshAdds = first;
    REQUIRE(bench.Frame(changes));
    RendererPolyte& polyte = bench.renderer.Polyte();
    const uint32 row = polyte.RowOf(0);
    REQUIRE(row != NoPolyteMesh);

    PageSource duplicate(bench.allocator, bench.polyte);
    RenderMeshPolyteDesc duplicateDesc = bench.polyte.Desc(&duplicate);
    RenderMeshAdd second[] = {{BoxMeshId(), bench.mesh.desc}};
    second[0].desc.polyte = &duplicateDesc;
    changes.meshAdds = second;
    REQUIRE(bench.Frame(changes));
    CHECK(duplicate.releases == 1 && bench.source.releases == 0);
    CHECK(polyte.RowOf(0) == row);
    const RenderMesh* kept = bench.renderer.Meshes().Find(BoxMeshId());
    REQUIRE(kept != nullptr);
    CHECK(kept->polyteRow == row);

    // 표의 수는 맞고 내용이 틀리다. 메시도 남지 않는다.
    PageSource broken(bench.allocator, bench.polyte);
    RenderMeshPolyteDesc brokenDesc = bench.polyte.Desc(&broken);
    Array<uint8> zeros(bench.allocator);
    REQUIRE(zeros.TryResize(brokenDesc.tables.Size()));
    brokenDesc.tables = zeros.View();
    RenderMeshAdd third[] = {{BoxMeshId(4), bench.mesh.desc}};
    third[0].desc.polyte = &brokenDesc;
    changes.meshAdds = third;
    REQUIRE(bench.Frame(changes));
    CHECK(broken.releases == 1 && polyte.RowOf(4) == NoPolyteMesh);
    CHECK(bench.renderer.Meshes().Find(BoxMeshId(4)) == nullptr);
}

// 스킨 메시를 Polyte로 그리는지를 packet의 자리에 적는다(8.1.1절). Polyte 메시가 없어도 답한다.
TEST(Renderer_ReportsPolyteUse) {
    RendererBench bench;
    REQUIRE(bench.ready);
    RenderPolyteReport report;
    ViewDesc views[2];
    for (uint32 index = 0; index < 2; ++index) {
        views[index].id = ViewId{SlotHandle{index, 1}};
        views[index].renderSize = IntVec2(64, 64);
        views[index].bufferSize = views[index].renderSize;
        views[index].outputSize = views[index].renderSize;
        views[index].renderPath = RenderPath::ForwardPlus;
    }

    uint32 viewCount = 2;
    RenderSceneId scene = Scene;
    const auto frame = [&]() noexcept {
        RendererFramePacket packet;
        packet.scene = scene;
        packet.views = Span<const ViewDesc>(views, viewCount);
        packet.polyteReport = &report;
        return bench.renderer.ApplyFrame(packet, bench.renderer.FrameNumber() + 1).IsOk();
    };
    constexpr RenderPolyteUse All{true, true, true};
    constexpr RenderPolyteUse Nothing{false, true, false};
    CHECK(report.Read(Scene.index) == All);
    // view의 렌더 경로는 게임 lane이 본다. 렌더러가 버린 view도 답을 바꾸지 않는다.
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == All);

    PolyteSettings settings;
    settings.allowMasked = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == (RenderPolyteUse{true, false, true}));
    settings.allowMasked = true;
    settings.allowSkinned = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == (RenderPolyteUse{false, true, true}));
    settings = PolyteSettings{};
    settings.materialOverrides = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == (RenderPolyteUse{true, true, false}));
    // view가 없는 packet도 답을 적는다.
    bench.renderer.Polyte().SetSettings(PolyteSettings{});
    viewCount = 0;
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == All);
    viewCount = 2;
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == All);

    PolyteCaps caps;
    caps.supported = true;
    caps.deferredShaders = false;
    caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
    bench.renderer.SetPolyteCaps(caps);
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == Nothing);

    // 다른 장면의 답은 읽지 않는다.
    CHECK(report.Read(Scene.index + 1) == All);
    scene.index = Scene.index + 1;
    REQUIRE(frame());
    CHECK(report.Read(Scene.index) == All && report.Read(scene.index) == Nothing);
}
} // namespace renderer_polyte_tests_file
