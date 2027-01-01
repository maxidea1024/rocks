#include "RendererTestMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/TerrainEditorDisplay.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/Renderer.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 투명 지형을 렌더러 프레임으로 보는 시험이다(Docs/Design/Renderer 45.2.12절 TNR1d2): 메시와 섞은
// 정렬, 물체별 반투명 그림자.
namespace terrain_translucent_tests_file {

using namespace rocks;
using render::InstanceBatch;
using render::MeshPass;
using render::RenderMaterialId;

namespace {

constexpr render::RenderSceneId Scene{13, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr uint32 SubsectionQuads = 63;
constexpr uint32 Subsections = 2;
constexpr int32 MaxLod = 5;
constexpr render::RenderMeshId CubeMesh{SlotHandle{0, 1}};
constexpr RenderMaterialId BlendMaterial{SlotHandle{0, 1}};
constexpr render::RenderTerrainId BlendTerrain{SlotHandle{0, 1}};
const RenderMaterialId BlendMaterials[1] = {BlendMaterial};
const uint8 AllLodsFirst[MaxLod + 1] = {0, 0, 0, 0, 0, 0};

// 원점에서 +X를 보는 카메라 앞, bounds 중심이 center(cm)인 투명 component다.
render::TerrainRenderDesc BlendTerrainAt(const Vec3d& center, int32 priority) noexcept {
    render::TerrainRenderDesc desc;
    desc.componentSizeQuads = SubsectionQuads * Subsections;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    desc.localToWorld = Mat4d::Translation(center - Vec3d(63.0, 63.0, 0.0));
    desc.localBounds.center = Vec3d(63.0, 63.0, 0.0);
    desc.localBounds.extent = Vec3d(63.0, 63.0, 10.0);
    desc.localBounds.sphereRadius = 90.0;
    desc.bounds.origin = center;
    desc.bounds.boxExtent = Vec3d(63.0, 63.0, 10.0);
    desc.bounds.sphereRadius = 90.0;
    desc.heightmap = render::RenderTextureRef{SlotHandle{3, 1}};
    desc.heightmapSize = IntVec2(256, 128);
    desc.materials = BlendMaterials;
    desc.lodToMaterial = AllLodsFirst;
    desc.lastLodIndex = MaxLod;
    desc.translucencySortPriority = priority;
    return desc;
}

// 투명 cube 메시 여럿과 투명 지형 하나를 가진 장면이다(머티리얼은 하나를 같이 쓴다).
struct BlendBench {
    BlendBench() noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, FrameSlots}),
          material(allocator, Options()) {
        renderer.SetMaterialContext(&context.context);
        stream.location = 0;
        stream.format = graphics::VertexFormat::Float3;
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.6;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.horizontalFov = math::HalfPi<double>;
        view.nearPlane = 10.0;
        view.renderSize = IntVec2(64, 64);
        view.bufferSize = IntVec2(64, 64);
        ready = material.ready;
    }

    static renderer_test::TestMaterialOptions Options() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        return options;
    }

    // meshX(cm)마다 메시 하나를 놓은 첫 프레임을 만든다.
    bool Begin(Span<const Vec3d> meshCenters, const render::TerrainRenderDesc& terrain,
               Span<const render::RenderLightAdd> lights = {}) noexcept {
        const render::RenderMaterialAdd materialAdds[] = {{BlendMaterial, material.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{CubeMesh, mesh}};
        const render::RenderTerrainAdd terrainAdds[] = {{BlendTerrain, terrain}};
        Array<render::RenderInstanceAdd> adds(allocator);
        for (usize index = 0; index < meshCenters.Size(); ++index) {
            render::RenderInstanceAdd add;
            add.id = render::RenderInstanceId{SlotHandle{static_cast<uint32>(index), 1}};
            add.desc.mesh = CubeMesh;
            add.desc.localToWorld = Mat4d::Translation(meshCenters[index]);
            add.desc.actorWorldPosition = meshCenters[index];
            add.desc.sectionMaterials = BlendMaterials;
            if (!adds.TryPushBack(add)) {
                return false;
            }
        }

        render::RendererFramePacket packet;
        packet.changes.materialAdds = materialAdds;
        packet.changes.meshAdds = meshAdds;
        packet.changes.terrainAdds = terrainAdds;
        packet.changes.adds = adds.View();
        packet.changes.lightAdds = lights;
        return Apply(packet);
    }

    bool Update(const render::TerrainRenderDesc& terrain) noexcept {
        const render::RenderTerrainUpdate updates[] = {{BlendTerrain, terrain}};
        render::RendererFramePacket packet;
        packet.changes.terrainUpdates = updates;
        return Apply(packet);
    }

    bool Apply(render::RendererFramePacket& packet) noexcept {
        packet.scene = Scene;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk() &&
               renderer.Views().Size() == 1;
    }

    // 투명 묶음의 순서다. 지형은 -1, 메시는 인스턴스 행 번호다.
    bool OrderIs(Span<const int32> expected) const noexcept {
        const render::RenderViewResult& result = renderer.Views()[0];
        const Span<const InstanceBatch> batches = result.translucentBatches.View();
        if (batches.Size() != expected.Size() || result.terrainCullRows.Size() != 1) {
            return false;
        }

        const uint32 terrainGpuRow = result.terrainCullRows[0];
        const render::RenderScene* scene = renderer.FindScene(Scene);
        const render::GpuScene* gpuScene = renderer.FindGpuScene(Scene);
        if (scene == nullptr || gpuScene == nullptr) {
            return false;
        }

        for (usize index = 0; index < batches.Size(); ++index) {
            const InstanceBatch& batch = batches[index];
            const bool terrain = expected[index] < 0;
            const uint32 gpuRow =
                terrain ? terrainGpuRow : gpuScene->GpuRowOf(static_cast<uint32>(expected[index]));
            // 메시는 모두 보이므로 후보 번호가 행 번호다. 투명 지형은 늘 그린다(27.10절).
            const uint32 candidate = render::InstanceCandidateFinalGroup |
                                     (terrain ? render::InstanceCandidateAlwaysSelected
                                              : static_cast<uint32>(expected[index]));
            if (batch.pass != MeshPass::Translucent || batch.count != 1 ||
                (batch.terrainRow != render::NoTerrainRow) != terrain ||
                renderer.InstanceIndices()[batch.offset] != gpuRow ||
                renderer.InstanceCandidates()[batch.offset] != candidate) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    render::Renderer renderer;
    renderer_test::TestMaterial material;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc view;
    bool ready = false;
};

constexpr int32 TerrainEntry = -1;

} // namespace

// 투명 지형은 depth·base·그림자가 없고 메시와 한 목록에서 정렬된다. 우선순위가 같으면 먼 것부터,
// 우선순위가 작으면 카메라에 더 가까워도 먼저, 거리까지 같으면 메시가 먼저다.
TEST(Renderer_TerrainTranslucentSortsWithMeshes) {
    BlendBench bench;
    REQUIRE(bench.ready);
    const Vec3d centers[] = {Vec3d(300.0, 0.0, 0.0), Vec3d(900.0, 0.0, 0.0)};
    REQUIRE(bench.Begin(centers, BlendTerrainAt(Vec3d(600.0, 0.0, 0.0), 0)));
    CHECK(bench.renderer.Views()[0].terrainDraws.IsEmpty());
    const int32 between[] = {1, TerrainEntry, 0};
    CHECK(bench.OrderIs(between));

    // 지형 모듈이 보내는 우선순위 −1이다. 메시 둘보다 가깝지만 먼저 그린다.
    REQUIRE(bench.Update(BlendTerrainAt(Vec3d(200.0, 0.0, 0.0), -1)));
    const int32 lowFirst[] = {TerrainEntry, 1, 0};
    CHECK(bench.OrderIs(lowFirst));

    // 우선순위가 크면 가장 멀어도 마지막이다.
    REQUIRE(bench.Update(BlendTerrainAt(Vec3d(2000.0, 0.0, 0.0), 1)));
    const int32 highLast[] = {1, 0, TerrainEntry};
    CHECK(bench.OrderIs(highLast));

    // 같은 우선순위, 같은 거리다.
    REQUIRE(bench.Update(BlendTerrainAt(centers[1], 0)));
    const int32 tied[] = {1, TerrainEntry, 0};
    CHECK(bench.OrderIs(tied));

    // 묶음은 그 view의 LOD 블록과 고른 LOD를 가리킨다.
    for (const InstanceBatch& batch : bench.renderer.Views()[0].translucentBatches) {
        if (batch.terrainRow != render::NoTerrainRow) {
            CHECK(batch.terrainRow == 0 && batch.terrainLodBlock == 0 &&
                  batch.terrainLod <= static_cast<uint32>(MaxLod) &&
                  batch.material == BlendMaterial);
        }
    }
}

// 볼륨 반투명 그림자: 켠 투명 지형만 그림자 하나를 만들고 setup은 지형 행을 갖는다. 보통 그림자
// 항목은 없다.
TEST(Renderer_TerrainTranslucentShadow) {
    BlendBench bench;
    REQUIRE(bench.ready);
    // 그림자 해상도는 화면 반지름에서 나온다. 64 픽셀 화면이면 최소 해상도 아래라 켜도 빠진다.
    bench.view.renderSize = IntVec2(512, 512);
    bench.view.bufferSize = IntVec2(512, 512);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, -1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.castShadows = true;
    sun.castTranslucentShadows = true;
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    render::TerrainRenderDesc terrain = BlendTerrainAt(Vec3d(400.0, 0.0, 0.0), -1);
    const Vec3d centers[] = {Vec3d(300.0, 0.0, 0.0)};
    REQUIRE(bench.Begin(centers, terrain, lights));
    CHECK(bench.renderer.Shadows().terrainDraws.IsEmpty());
    CHECK(bench.renderer.TranslucentShadows().shadows.IsEmpty());

    terrain.castVolumetricTranslucentShadow = true;
    REQUIRE(bench.Update(terrain));
    const render::TranslucentShadowFrame& frame = bench.renderer.TranslucentShadows();
    REQUIRE(frame.shadows.Size() == 1);
    const render::TranslucentShadowSetup& setup = frame.shadows[0];
    CHECK(setup.terrainRow == 0 && setup.lightRow == 0 && setup.placed);
    // directional 투영은 bounds 구에 맞춘다.
    CHECK(setup.orthographic && setup.halfWidth >= terrain.bounds.sphereRadius);
    shader::ShaderFloat4 rows[render::TranslucentShadowFloat4Count];
    render::PackTranslucentShadowData(setup, sun, Vec3d(), frame.atlasSize, rows);
    CHECK(setup.gpuRow != render::NoGpuSceneRow);
    CHECK(rows[8].z == 1.0f && rows[8].w == static_cast<float>(setup.gpuRow));
    // 깊이 pass는 드리우는 지형 하나를 그 view의 LOD로 그린다.
    REQUIRE(frame.ranges.Size() == 1 && frame.ranges[0].count == 1);
    const render::InstanceBatch& batch = frame.batches[frame.ranges[0].offset];
    CHECK(batch.pass == render::MeshPass::Translucent && batch.terrainRow == 0 &&
          batch.terrainLodBlock == 0 && batch.material == BlendMaterial && batch.count == 1);
    CHECK(bench.renderer.InstanceIndices()[batch.offset] == setup.gpuRow);
    CHECK(bench.renderer.Shadows().terrainDraws.IsEmpty());
}

// 편집 표시는 볼륨 반투명 그림자를 바꾸지 않는다. 투명 지형의 바탕을 불투명으로 바꿔도 그림자가
// 남고, 불투명 지형에 투명 머티리얼을 덧그려도 그림자가 생기지 않는다.
TEST(Renderer_TerrainTranslucentShadowIgnoresEditorDisplay) {
    BlendBench bench;
    REQUIRE(bench.ready);
    bench.view.renderSize = IntVec2(512, 512);
    bench.view.bufferSize = IntVec2(512, 512);
    bench.view.editorView = true;
    renderer_test::TestMaterial opaque(bench.allocator, {});
    REQUIRE(opaque.ready);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, -1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.castShadows = true;
    sun.castTranslucentShadows = true;
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    render::TerrainRenderDesc terrain = BlendTerrainAt(Vec3d(400.0, 0.0, 0.0), 0);
    terrain.castVolumetricTranslucentShadow = true;
    REQUIRE(bench.Begin({}, terrain, lights));
    REQUIRE(bench.renderer.TranslucentShadows().shadows.Size() == 1);

    constexpr RenderMaterialId OpaqueMaterial{SlotHandle{1, 1}};
    const RenderMaterialId opaqueMaterials[] = {OpaqueMaterial};
    const render::RenderMaterialAdd materialAdds[] = {{OpaqueMaterial, opaque.Desc()}};
    const render::RenderTerrainEditorDisplayUpdate opaqueBase[] = {
        {BlendTerrain, opaqueMaterials, {}}};
    render::RendererFramePacket replaced;
    replaced.changes.materialAdds = materialAdds;
    replaced.changes.terrainEditorDisplayUpdates = opaqueBase;
    REQUIRE(bench.Apply(replaced));
    CHECK(bench.renderer.Views()[0].translucentBatches.IsEmpty());
    CHECK(bench.renderer.TranslucentShadows().shadows.Size() == 1);

    terrain.materials = opaqueMaterials;
    const render::RenderTerrainUpdate updates[] = {{BlendTerrain, terrain}};
    const render::TerrainEditorOverlay overlays[] = {{BlendMaterial}};
    const render::RenderTerrainEditorDisplayUpdate overlay[] = {{BlendTerrain, {}, overlays}};
    render::RendererFramePacket covered;
    covered.changes.terrainUpdates = updates;
    covered.changes.terrainEditorDisplayUpdates = overlay;
    REQUIRE(bench.Apply(covered));
    CHECK(bench.renderer.Views()[0].translucentBatches.Size() == 1);
    CHECK(bench.renderer.TranslucentShadows().shadows.IsEmpty());
}

} // namespace terrain_translucent_tests_file
