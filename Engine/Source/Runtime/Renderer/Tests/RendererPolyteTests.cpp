#include "PolyteStreamingTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Shared/GpuSceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 렌더러가 Polyte 메시를 받고 GPU Scene에 적는 시험이다(Docs/Design/Polyte 1.3절과 4.1절).
using namespace rocks;
using namespace rocks::render;

namespace renderer_polyte_tests_file {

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

void BuildPolyteSphere(StreamedMesh& out) {
    polyte_test::TestMesh sphere(out.tables.GetAllocator());
    polyte_test::MakeSphere(sphere, 24, 48, 1);
    out.Build(sphere, 1);
}

// 메시 0에는 Polyte가 있고 메시 1에는 없는 장면이다.
struct EntryBench {
    EntryBench() noexcept
        : polyte(allocator), source(allocator, polyte), mesh(50.0),
          masked(allocator, MaskedOptions()), translucent(allocator, TranslucentOptions()),
          sky(allocator, SkyOptions()), meshes(allocator), materials(allocator),
          scene(allocator, Scene), gpu(allocator, GpuSceneDesc{64, FrameSlots}) {
        BuildPolyteSphere(polyte);
        desc = polyte.Desc(&source);
        RenderMeshDesc withPolyte = mesh.desc;
        withPolyte.polyte = &desc;
        ready = materials.ready && masked.ready && translucent.ready && sky.ready &&
                materials.table.Add(MaskedId, masked.Desc()).IsOk() &&
                materials.table.Add(TranslucentId, translucent.Desc()).IsOk() &&
                materials.table.Add(SkyId, sky.Desc()).IsOk() &&
                meshes.Add(BoxMeshId(), withPolyte).IsOk() &&
                meshes.Add(BoxMeshId(1), mesh.desc).IsOk();
        if (ready) {
            meshes.SetPolyteRow(BoxMeshId(), PolyteRow);
        }
    }

    ~EntryBench() {
        scene.Clear(meshes, materials);
    }

    static TestMaterialOptions MaskedOptions() noexcept {
        TestMaterialOptions options;
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        options.shaderSet = 0x5B;
        return options;
    }

    static TestMaterialOptions TranslucentOptions() noexcept {
        TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        options.shaderSet = 0x5C;
        return options;
    }

    static TestMaterialOptions SkyOptions() noexcept {
        TestMaterialOptions options;
        options.isSky = true;
        options.shaderSet = 0x5D;
        return options;
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        return scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk() &&
               gpu.Update(scene, meshes, frame).IsOk();
    }

    static constexpr RenderMaterialId MaskedId{SlotHandle{1, 1}};
    static constexpr RenderMaterialId TranslucentId{SlotHandle{2, 1}};
    static constexpr RenderMaterialId SkyId{SlotHandle{3, 1}};
    static constexpr uint32 PolyteRow = 6;

    SystemAllocator allocator;
    StreamedMesh polyte;
    PageSource source;
    RenderMeshPolyteDesc desc;
    BoxMesh mesh;
    TestMaterial masked;
    TestMaterial translucent;
    TestMaterial sky;
    RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    RenderScene scene;
    GpuScene gpu;
    uint64 frame = 0;
    bool ready = false;
};

} // namespace renderer_polyte_tests_file

using namespace renderer_polyte_tests_file;

// 메시, 머티리얼, 플래그가 항목의 메시 행과 Masked 비트를 정한다(1.3절 1·3·5).
TEST(GpuScene_PolyteEntryFollowsTheConditions) {
    struct Case {
        uint32 mesh;
        RenderMaterialId material;
        uint32 extraFlags;
        bool drawn;
        bool masked;
    };

    const Case cases[] = {{0, renderer_test::DrawMaterialId, 0, true, false},
                          {1, renderer_test::DrawMaterialId, 0, false, false},
                          {0, renderer_test::DrawMaterialId, RenderInstanceNoPolyte, false, false},
                          {0, EntryBench::MaskedId, 0, true, true},
                          {0, EntryBench::MaskedId, RenderInstancePolyteForceMasked, true, false},
                          {0, EntryBench::TranslucentId, 0, false, false},
                          {0, EntryBench::SkyId, 0, false, false},
                          {0, RenderMaterialId{}, 0, false, false}};
    for (const Case& value : cases) {
        EntryBench bench;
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
              (value.drawn ? static_cast<float>(EntryBench::PolyteRow + 1) : 0.0f));
        CHECK(entry[GpuSceneWorldOffsetFloat4].w == 0.0f);
        const uint32 flags = static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w);
        CHECK(((flags & GpuSceneInstanceFlagPolyteMasked) != 0) == value.masked);
    }
}

// 머티리얼만 바뀌어도 그 행의 항목을 다시 적는다.
TEST(GpuScene_PolyteEntryFollowsMaterialChanges) {
    EntryBench bench;
    REQUIRE(bench.ready);
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(0.0));
    SceneChangeList changes;
    changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.gpu.UploadData()[GpuSceneWorldOffsetFloat4].z != 0.0f);
    bench.gpu.MarkUploaded();

    RenderMaterialAssignment assigned;
    assigned.instance = InstanceId(0);
    assigned.material = EntryBench::TranslucentId;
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

namespace renderer_polyte_tests_file {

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

} // namespace renderer_polyte_tests_file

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
