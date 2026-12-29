#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/InstanceLodSelection.h>
#include <Renderer/Renderer.h>
#include <Renderer/TranslucentShadows.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 인스턴스 묶음의 그림자가 쓰는 LOD 시험이다(Docs/Design/Renderer 55.6절): cascade는 자기 view,
// local 그림자는 묶음의 view 모두, 캐시에 담는 때, 물체별 반투명 그림자.
using namespace rocks;

namespace instance_lod_shadow_tests_file {

using render::RenderMeshId;
using render::SceneChangeList;
using render::ShadowViewKind;
using renderer_test::BoxMeshId;

namespace {

constexpr render::RenderSceneId Scene{31, 1, 0};
constexpr render::RenderMaterialId CoarseSurface{SlotHandle{1, 1}};

// 묶음 하나(X 1000의 인스턴스 하나)를 보는 view 하나 또는 둘이다. LOD 둘의 메시는 0과 1이다.
// 반지름 86.6이므로 화면 반지름은 약 77 ÷ 거리이고, 거리 1540부터 둘째 LOD다.
struct LodShadowBench {
    explicit LodShadowBench(const renderer_test::TestMaterialOptions& coarse = {}) noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          box(50.0), surface(allocator, {}), coarseSurface(allocator, coarse) {
        renderer.SetMaterialContext(&context.context);
        for (uint32 index = 0; index < 2; ++index) {
            views[index].id = render::ViewId{SlotHandle{index, 1}};
            views[index].horizontalFov = math::HalfPi<double>;
            views[index].nearPlane = 10.0;
            views[index].renderSize = IntVec2(1280, 720);
            views[index].bufferSize = IntVec2(1280, 720);
        }
    }

    bool Start(uint32 viewCount, uint32 flags = renderer_test::PlainInstanceFlags,
               bool castTranslucent = false) noexcept {
        const render::RenderMaterialAdd materials[] = {
            {renderer_test::DrawMaterialId, surface.Desc()}, {CoarseSurface, coarseSurface.Desc()}};
        const render::RenderMeshAdd meshes[] = {{BoxMeshId(0), box.desc}, {BoxMeshId(1), box.desc}};
        render::RenderInstanceGroupValues values = renderer_test::GroupValues(1);
        values.lodSelection = render::RenderInstanceLodSelection::Instance;
        const render::RenderInstanceAdd add =
            renderer_test::GroupAddOf(0, renderer_test::TranslationOf(1000.0), flags);
        renderer_test::GroupUpdate update(allocator, add.id, values);
        update.Spawn(0, renderer_test::GroupLocalAt(0.0, 0.0, 0.0));
        const render::RenderInstanceLod lods[] = {
            {0, BoxMeshId(0), renderer_test::DrawSectionMaterials, 1.0f},
            {1, BoxMeshId(1), Span<const render::RenderMaterialId>(&CoarseSurface, 1), 0.1f}};
        const render::RenderInstanceLods list{add.id, lods};

        render::RenderLightDesc sun;
        sun.kind = render::RenderLightKind::Directional;
        sun.direction = Vec3d(0.0, 0.0, 1.0);
        sun.tangent = Vec3d(1.0, 0.0, 0.0);
        sun.color = Vec3d(1.0, 1.0, 1.0);
        sun.castShadows = true;
        sun.castTranslucentShadows = castTranslucent;
        render::RenderLightDesc spot;
        spot.kind = render::RenderLightKind::Spot;
        spot.position = Vec3d(1000.0, 0.0, 600.0);
        spot.direction = Vec3d(0.0, 0.0, 1.0);
        spot.tangent = Vec3d(1.0, 0.0, 0.0);
        spot.color = Vec3d(1.0, 1.0, 1.0);
        spot.attenuationRadius = 2000.0;
        spot.cosOuterCone = 0.3f;
        spot.invCosConeDifference = 10.0f;
        spot.castShadows = true;
        const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun},
                                                 {render::RenderLightId{SlotHandle{1, 1}}, spot}};
        SceneChangeList changes;
        changes.materialAdds = materials;
        changes.meshAdds = meshes;
        changes.lightAdds = lights;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        changes.instanceLods = Span<const render::RenderInstanceLods>(&list, 1);
        usedViews = viewCount;
        return Frame(changes);
    }

    bool Frame(const SceneChangeList& changes = {}) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(views, usedViews);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // 배치한 그림자 view 가운데 kind이고 viewIndex(음수면 모두)인 것들이 그리는 LOD의 bit다.
    uint32 DrawnLods(ShadowViewKind kind, int32 viewIndex = -1) const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        uint32 drawn = 0;
        for (usize index = 0; index < frame.views.Size(); ++index) {
            const render::ShadowViewSetup& setup = frame.views[index];
            if (!setup.placed || setup.kind != kind ||
                (viewIndex >= 0 && setup.viewIndex != static_cast<uint32>(viewIndex))) {
                continue;
            }

            const render::ShadowViewBatches& range = frame.ranges[index];
            for (const render::InstanceBatch& batch :
                 frame.batches.View().Slice(range.depthOffset, range.depthCount)) {
                drawn |= 1u << batch.mesh.slot.index;
            }
        }

        return drawn;
    }

    // spot 그림자의 범위다. 없으면 빈 값이다.
    render::ShadowViewBatches SpotRange() const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        for (usize index = 0; index < frame.views.Size(); ++index) {
            if (frame.views[index].kind == ShadowViewKind::Spot && frame.views[index].placed) {
                return frame.ranges[index];
            }
        }

        return render::ShadowViewBatches{};
    }

    // spot 그림자가 그리는 것이 모두 정적 몫인가다.
    bool IsStatic() const noexcept {
        const render::ShadowViewBatches range = SpotRange();
        return range.depthCount == 1 && range.depthStaticCount == 1 && range.staticCasterCount == 1;
    }

    bool IsMoving() const noexcept {
        const render::ShadowViewBatches range = SpotRange();
        return range.depthCount == 1 && range.depthStaticCount == 0 && range.staticCasterCount == 0;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    render::Renderer renderer;
    renderer_test::BoxMesh box;
    renderer_test::TestMaterial surface;
    renderer_test::TestMaterial coarseSurface;
    render::ViewDesc views[2];
    uint32 usedViews = 1;
};

} // namespace

// cascade는 자기 화면과 같은 LOD를 그린다. 두 view가 같이 쓰는 spot은 더 자세한 쪽이다.
TEST(InstanceLodShadow_FollowsTheScreens) {
    LodShadowBench bench;
    REQUIRE(bench.surface.ready && bench.coarseSurface.ready);
    bench.views[1].cameraLocation = Vec3d(-2000.0, 0.0, 0.0);
    REQUIRE(bench.Start(2));
    REQUIRE(bench.renderer.Views().Size() == 2);
    CHECK(bench.renderer.Views()[0].instanceLods.Find(0)->lodMask == 1);
    CHECK(bench.renderer.Views()[1].instanceLods.Find(0)->lodMask == 2);
    CHECK(bench.DrawnLods(ShadowViewKind::Cascade, 0) == 1);
    CHECK(bench.DrawnLods(ShadowViewKind::Cascade, 1) == 2);
    CHECK(bench.DrawnLods(ShadowViewKind::Spot) == 1);
    CHECK(bench.renderer.Shadows().instanceLods.Groups().Size() == 1);

    // 화면의 pass도 그 view의 LOD다.
    for (uint32 index = 0; index < 2; ++index) {
        const Array<render::InstanceBatch>& batches = bench.renderer.Views()[index].batches;
        REQUIRE(batches.Size() == 1);
        CHECK(batches[0].mesh == BoxMeshId(index));
    }

    // 먼 view 하나면 spot도 그 LOD다. 공유하는 표는 비운다.
    bench.views[0] = bench.views[1];
    bench.usedViews = 1;
    REQUIRE(bench.Frame());
    CHECK(bench.DrawnLods(ShadowViewKind::Cascade) == 2);
    CHECK(bench.DrawnLods(ShadowViewKind::Spot) == 2);
    CHECK(bench.renderer.Shadows().instanceLods.Groups().IsEmpty());
}

// LOD가 바뀐 묶음은 한동안 움직이는 물체로 그리고, 그 뒤에 캐시에 담는다. 담은 서명은 LOD마다
// 다르다.
TEST(InstanceLodShadow_WaitsBeforeCaching) {
    LodShadowBench bench;
    REQUIRE(bench.surface.ready && bench.coarseSurface.ready && bench.Start(1));
    uint64 hashes[2] = {};
    for (uint32 lod = 0; lod < 2; ++lod) {
        if (lod == 1) {
            bench.views[0].cameraLocation = Vec3d(-2000.0, 0.0, 0.0);
            REQUIRE(bench.Frame());
        }

        for (uint64 passed = 0; passed < render::InstanceLodSettleFrames; ++passed) {
            CHECK(bench.IsMoving());
            REQUIRE(bench.Frame());
        }

        REQUIRE(bench.IsStatic());
        CHECK(bench.DrawnLods(ShadowViewKind::Spot) == 1u << lod);
        hashes[lod] = bench.renderer.Shadows()
                          .staticCasters[bench.SpotRange().staticCasterOffset]
                          .instanceLodHash;
        // 그대로면 계속 담겨 있다.
        REQUIRE(bench.Frame());
        CHECK(bench.IsStatic());
    }

    CHECK(hashes[0] != hashes[1]);
}

// 둘째 LOD만 투명하면 그 LOD를 쓸 때만 물체별 반투명 그림자가 있다.
TEST(InstanceLodShadow_TranslucentShadowsUseTheChosenLod) {
    renderer_test::TestMaterialOptions glass;
    glass.blendMode = BlendMode::Translucent;
    LodShadowBench bench(glass);
    REQUIRE(bench.surface.ready && bench.coarseSurface.ready);
    REQUIRE(bench.Start(1,
                        renderer_test::PlainInstanceFlags |
                            render::RenderInstanceCastVolumetricTranslucentShadow,
                        true));
    CHECK(bench.renderer.TranslucentShadows().shadows.IsEmpty());

    // 멀면 그림자가 최소 해상도 아래일 수 있어 카메라 대신 배율을 바꾼다.
    render::RenderInstanceGroupValues values = renderer_test::GroupValues(1);
    values.lodSelection = render::RenderInstanceLodSelection::Instance;
    values.lodScreenScale = 4.0f;
    renderer_test::GroupUpdate update(bench.allocator, renderer_test::InstanceId(0), values);
    REQUIRE(bench.Frame(renderer_test::GroupChanges(update.View())));
    const render::TranslucentShadowFrame& frame = bench.renderer.TranslucentShadows();
    REQUIRE((frame.shadows.Size() == 1 && frame.shadows[0].placed && frame.ranges[0].count == 1));
    CHECK(frame.batches[frame.ranges[0].offset].mesh == BoxMeshId(1));
}

} // namespace instance_lod_shadow_tests_file
