#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/Renderer.h>
#include <Renderer/TranslucentShadows.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 물체별 반투명 그림자 시험이다(Docs/Design/Renderer 55.5절 RSI3a).
namespace instance_group_translucent_shadow_tests_file {

using namespace rocks;

namespace {

constexpr render::RenderSceneId Scene{17, 1, 0};
constexpr uint32 GroupSlots = 70;
constexpr uint32 OccupiedSlots[] = {0, 3, 69};

} // namespace

// 묶음은 합친 경계로 그림자 하나를 갖는다. 그림자는 묶음의 GPU 행 구간을 알고(self-shadow), 깊이
// pass는 있는 인스턴스를 모두 그린다. 낱개 메시는 행 하나다.
TEST(Renderer_InstanceGroupTranslucentShadow) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial material(allocator, options);
    REQUIRE(material.ready);

    constexpr uint32 Flags =
        renderer_test::PlainInstanceFlags | render::RenderInstanceCastVolumetricTranslucentShadow;
    const renderer_test::BoxMesh box(50.0);
    render::RenderInstanceAdd adds[] = {
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(500.0, -300.0), Flags),
        renderer_test::InstanceAddOf(1, renderer_test::TranslationOf(600.0), Flags)};
    adds[1].desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
    render::RenderInstanceGroupValues values;
    values.slotCount = GroupSlots;
    renderer_test::GroupUpdate update(allocator, adds[1].id, values);
    for (usize index = 0; index < 3; ++index) {
        update.Spawn(OccupiedSlots[index],
                     renderer_test::GroupLocalAt(0.0, 100.0 * static_cast<double>(index), 0.0));
    }

    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.direction = Vec3d(0.0, 0.0, -1.0);
    sun.tangent = Vec3d(1.0, 0.0, 0.0);
    sun.color = Vec3d(1.0, 1.0, 1.0);
    sun.castShadows = true;
    sun.castTranslucentShadows = true;
    const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    const render::RenderMaterialAdd materials[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    const render::RenderMeshAdd meshes[] = {{renderer_test::BoxMeshId(), box.desc}};
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    // 작은 화면이면 그림자가 최소 해상도 아래라 빠진다.
    view.renderSize = IntVec2(512, 512);
    view.bufferSize = IntVec2(512, 512);

    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const render::ViewDesc>(&view, 1);
    packet.changes.materialAdds = materials;
    packet.changes.meshAdds = meshes;
    packet.changes.lightAdds = lights;
    packet.changes.adds = adds;
    packet.changes.instanceGroupUpdates =
        Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));

    const render::RenderScene* const scene = renderer.FindScene(Scene);
    const render::GpuScene* const gpuScene = renderer.FindGpuScene(Scene);
    REQUIRE((scene != nullptr && gpuScene != nullptr));
    const render::TranslucentShadowFrame& frame = renderer.TranslucentShadows();
    REQUIRE((frame.shadows.Size() == 2 && frame.ranges.Size() == 2));
    const render::TranslucentShadowSetup& single = frame.shadows[0];
    const render::TranslucentShadowSetup& group = frame.shadows[1];
    REQUIRE((single.instanceRow == 0 && group.instanceRow == 1 && single.placed && group.placed));
    CHECK(single.gpuRow == gpuScene->GpuRowOf(0) && single.gpuRowCount == 1);

    const render::ElementRange rows = gpuScene->GroupRowsOf(1);
    REQUIRE(rows.count >= GroupSlots);
    CHECK(group.gpuRow == rows.first && group.gpuRowCount == rows.count);
    // 투영은 합친 경계에 맞는다.
    CHECK(group.halfWidth == scene->WorldBounds(1).sphereRadius && group.halfWidth > 100.0);
    CHECK(group.origin == scene->WorldBounds(1).origin);

    uint32 drawn = 0;
    bool isListed[3] = {};
    const render::TranslucentShadowBatches& range = frame.ranges[1];
    for (uint32 at = range.offset; at < range.offset + range.count; ++at) {
        const render::InstanceBatch& batch = frame.batches[at];
        CHECK(batch.pass == render::MeshPass::Translucent);
        for (uint32 instance = 0; instance < batch.count; ++instance) {
            const uint32 gpuRow = renderer.InstanceIndices()[batch.offset + instance];
            for (usize index = 0; index < 3; ++index) {
                isListed[index] = isListed[index] || gpuRow == rows.first + OccupiedSlots[index];
            }

            ++drawn;
        }
    }

    CHECK(drawn == 3 && isListed[0] && isListed[1] && isListed[2]);
}

} // namespace instance_group_translucent_shadow_tests_file
