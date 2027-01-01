#include "PolyteSceneBench.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// 렌더러가 view마다 물체를 대체 머티리얼의 Polyte와 원래 머티리얼의 보통 메시 가운데 하나로만
// 그리는 시험이다(Docs/Design/Polyte 12.3.1절).
using namespace rocks;
using namespace rocks::render;

namespace renderer_polyte_override_tests_file {

using polyte_scene_test::BuildPolyteSphere;
using polyte_streaming_test::PageSource;
using polyte_streaming_test::StreamedMesh;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;

constexpr RenderSceneId Scene{12, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr RenderMaterialId GlassId{SlotHandle{1, 1}};
constexpr RenderMaterialId WaterId{SlotHandle{2, 1}};
constexpr RenderMaterialId VolumeId{SlotHandle{3, 1}};
// 물체 0, 1, 2의 원래 머티리얼은 유리, 물, 볼륨이고 대체는 모두 불투명이다. 물체 3은 대체가 없는
// 유리다.
constexpr RenderMaterialId Originals[] = {GlassId, WaterId, VolumeId, GlassId};
constexpr uint32 ObjectCount = 4;
constexpr uint32 PlainGlass = 3;

// 반투명이 만드는 항목을 모두 갖는 유리다.
TestMaterialOptions GlassOptions() noexcept {
    TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    options.usesDistortion = true;
    options.writesVelocity = true;
    options.frontLayerTranslucency = true;
    // 앞층 반사 pass는 빛을 받는 shading model만 그린다.
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    options.shaderSet = 0x61;
    return options;
}

TestMaterialOptions WaterOptions() noexcept {
    TestMaterialOptions options;
    options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    options.shaderSet = 0x62;
    return options;
}

TestMaterialOptions VolumeOptions() noexcept {
    TestMaterialOptions options = renderer_test::VolumeMaterialOptions();
    options.shaderSet = 0x63;
    return options;
}

ViewDesc ViewOf(uint32 index, RenderPath path) noexcept {
    ViewDesc view;
    view.id = ViewId{SlotHandle{index, 1}};
    view.horizontalFov = math::HalfPi<double>;
    view.nearPlane = 10.0;
    // 작은 화면이면 물체별 반투명 그림자가 최소 해상도 아래라 빠진다.
    view.renderSize = IntVec2(512, 512);
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.renderPath = path;
    view.post.dynamicGlobalIlluminationMethod = DynamicGiMethod::Radia;
    view.post.reflectionMethod = ReflectionMethod::Radia;
    view.post.radia.reflectionFrontLayer = true;
    return view;
}

struct RendererBench {
    RendererBench() noexcept
        : scheduler(allocator), polyte(allocator), source(allocator, polyte), mesh(50.0),
          opaque(allocator, {}), glass(allocator, GlassOptions()), water(allocator, WaterOptions()),
          volume(allocator, VolumeOptions()),
          renderer(allocator, RendererDesc{&scheduler, FrameSlots}) {
        BuildPolyteSphere(polyte);
        renderer.SetMaterialContext(&context.context);
        PolyteCaps caps;
        caps.supported = true;
        caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
        renderer.SetPolyteCaps(caps);
        // 앞층 반사는 Radia 반사가 있는 view만 그린다.
        IndirectLightingCaps lighting;
        lighting.radiaImplemented = true;
        lighting.radiaDevice = true;
        lighting.meshDistanceFields = true;
        lighting.radiaReflectionsImplemented = true;
        renderer.SetIndirectLightingCaps(lighting);
        desc = polyte.Desc(&source);
        mesh.desc.polyte = &desc;
        ready = opaque.ready && glass.ready && water.ready && volume.ready;
    }

    // 렌더러의 소멸자는 진행 읽기의 complete를 기다린다.
    ~RendererBench() {
        source.CompleteAll();
    }

    bool Start(Span<const ViewDesc> views) noexcept {
        const RenderMeshAdd meshes[] = {{BoxMeshId(), mesh.desc}};
        const RenderMaterialAdd materials[] = {{DrawMaterialId, opaque.Desc()},
                                               {GlassId, glass.Desc()},
                                               {WaterId, water.Desc()},
                                               {VolumeId, volume.Desc()}};
        RenderInstanceAdd instances[ObjectCount];
        for (uint32 index = 0; index < ObjectCount; ++index) {
            instances[index] = renderer_test::InstanceAddOf(
                index, renderer_test::TranslationOf(600.0, 150.0 * index - 225.0),
                PlainInstanceFlags | RenderInstanceCastVolumetricTranslucentShadow);
            instances[index].desc.sectionMaterials =
                Span<const RenderMaterialId>(&Originals[index], 1);
            if (index != PlainGlass) {
                instances[index].desc.polyteSectionMaterials = renderer_test::DrawSectionMaterials;
            }
        }

        RenderLightDesc sun;
        sun.kind = RenderLightKind::Directional;
        sun.direction = Vec3d(0.0, 0.0, -1.0);
        sun.tangent = Vec3d(1.0, 0.0, 0.0);
        sun.color = Vec3d(1.0, 1.0, 1.0);
        sun.castShadows = true;
        sun.castTranslucentShadows = true;
        const RenderLightAdd lights[] = {{RenderLightId{SlotHandle{0, 1}}, sun}};
        SceneChangeList changes;
        changes.meshAdds = meshes;
        changes.materialAdds = materials;
        changes.adds = instances;
        changes.lightAdds = lights;
        // 볼륨 머티리얼은 볼륨 안개가 있는 view에만 그린다.
        changes.fogChanged = true;
        changes.fog.present = true;
        changes.fog.density[0] = 2.0e-5f;
        changes.fog.volumetricFog = true;
        return Frame(views, changes) && Frame(views);
    }

    bool Frame(Span<const ViewDesc> views, const SceneChangeList& changes = {}) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = views;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // batches가 그리는 물체의 비트다.
    uint32 ObjectsIn(const Array<InstanceBatch>& batches) const noexcept {
        const GpuScene& gpuScene = *renderer.FindGpuScene(Scene);
        uint32 objects = 0;
        for (const InstanceBatch& batch : batches) {
            for (uint32 at = 0; at < batch.count; ++at) {
                for (uint32 index = 0; index < ObjectCount; ++index) {
                    const bool isDrawn =
                        renderer.InstanceIndices()[batch.offset + at] == gpuScene.GpuRowOf(index);
                    objects |= isDrawn ? 1u << index : 0u;
                }
            }
        }

        return objects;
    }

    // view가 대체 있는 물체를 usesPolyte가 말하는 한 가지로만 그리는가다. 대체가 없는 유리는 늘
    // 반투명이다.
    bool Draws(usize view, bool usesPolyte) const noexcept {
        constexpr uint32 Glass = 1u << 0;
        constexpr uint32 Water = 1u << 1;
        constexpr uint32 Volume = 1u << 2;
        constexpr uint32 Plain = 1u << PlainGlass;
        const RenderViewResult& result = renderer.Views()[view];
        const uint32 translucent = Plain | (usesPolyte ? 0u : Glass);
        const bool hasFrontLayer = result.view.renderPath == RenderPath::Deferred;
        const struct {
            const char* name;
            uint32 found;
            uint32 expected;
        } lists[] = {
            {"visible", static_cast<uint32>(result.visibleRows.Size()), ObjectCount},
            {"polyte", static_cast<uint32>(result.polyte.candidates.Size()), usesPolyte ? 3u : 0u},
            {"translucent", ObjectsIn(result.translucentBatches), translucent},
            {"distortion", ObjectsIn(result.distortionBatches), translucent},
            {"velocity", ObjectsIn(result.translucentVelocityBatches), translucent},
            {"front layer", ObjectsIn(result.radiaFrontLayerBatches),
             hasFrontLayer ? translucent : 0u},
            {"water", ObjectsIn(result.waterBatches), usesPolyte ? 0u : Water},
            {"volume", ObjectsIn(result.volumetricFogVoxelizeBatches), usesPolyte ? 0u : Volume}};
        bool same = true;
        for (const auto& list : lists) {
            if (list.found != list.expected) {
                same = false;
                fprintf(stderr, "view %llu %s: 0x%x (expected 0x%x)\n",
                        static_cast<unsigned long long>(view), list.name, list.found,
                        list.expected);
            }
        }

        return same;
    }

    // 물체별 반투명 그림자를 가진 물체의 비트다.
    uint32 TranslucentShadowObjects() const noexcept {
        uint32 objects = 0;
        for (const TranslucentShadowSetup& setup : renderer.TranslucentShadows().shadows) {
            objects |= 1u << setup.instanceRow;
        }

        return objects;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    StreamedMesh polyte;
    PageSource source;
    BoxMesh mesh;
    TestMaterial opaque;
    TestMaterial glass;
    TestMaterial water;
    TestMaterial volume;
    RenderMeshPolyteDesc desc;
    Renderer renderer;
    bool ready = false;
};

// Deferred view는 대체 머티리얼을 Polyte로 그리고 반투명, 굴절, 물 묶음에 넣지 않는다. Forward+
// view는 원래 머티리얼을 그린다. 두 view를 함께 그려도, 번갈아 그려도 같다.
TEST(Renderer_PolyteOverride_EachViewDrawsOnce) {
    RendererBench bench;
    const ViewDesc both[] = {ViewOf(0, RenderPath::Deferred), ViewOf(1, RenderPath::ForwardPlus)};
    REQUIRE(bench.ready && bench.Start(both));
    CHECK(bench.Draws(0, true) && bench.Draws(1, false));
    // Forward+ view가 유리로 그리므로 그 물체도 반투명 그림자를 갖는다.
    CHECK(bench.TranslucentShadowObjects() == (1u << 0 | 1u << PlainGlass));

    const RenderScene& scene = *bench.renderer.FindScene(Scene);
    const uint64 stamp = scene.IndirectStamp(0);
    for (const bool deferred : {true, false, true}) {
        REQUIRE(bench.Frame(Span<const ViewDesc>(&both[deferred ? 0 : 1], 1)));
        CHECK(bench.Draws(0, deferred));
        CHECK(bench.TranslucentShadowObjects() == ((deferred ? 0u : 1u << 0) | 1u << PlainGlass));
        // 카드는 Polyte를 그리는 view가 없어도 대체 머티리얼이고, 다시 찍지 않는다.
        CHECK(scene.UsesPolyteOverride(0) && scene.IndirectStamp(0) == stamp);
        REQUIRE(!scene.IndirectDrawItems(0).IsEmpty());
        for (const DrawItemKey& item : scene.IndirectDrawItems(0)) {
            CHECK(item.pass != MeshPass::BasePass || item.material == DrawMaterialId);
        }
    }
}

// 설정이나 장치가 대체를 쓰지 못하면 Deferred view도 원래 머티리얼로 그리고, 돌아오면 다시 쓴다.
TEST(Renderer_PolyteOverride_FollowsTheSettings) {
    RendererBench bench;
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    REQUIRE(bench.ready && bench.Start(views));
    CHECK(bench.Draws(0, true));

    PolyteSettings settings;
    settings.materialOverrides = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(bench.Frame(views));
    CHECK(bench.Draws(0, false));
    const RenderScene& scene = *bench.renderer.FindScene(Scene);
    CHECK(!scene.UsesPolyteOverride(0) && !scene.HasDistanceFieldMaterials(0));

    settings.materialOverrides = true;
    settings.enabled = false;
    bench.renderer.Polyte().SetSettings(settings);
    REQUIRE(bench.Frame(views));
    CHECK(bench.Draws(0, false) && !scene.UsesPolyteOverride(0));

    bench.renderer.Polyte().SetSettings(PolyteSettings{});
    REQUIRE(bench.Frame(views));
    CHECK(bench.Draws(0, true) && scene.UsesPolyteOverride(0));

    bench.renderer.SetPolyteCaps(PolyteCaps{});
    REQUIRE(bench.Frame(views));
    CHECK(bench.Draws(0, false) && !scene.UsesPolyteOverride(0));
}

} // namespace renderer_polyte_override_tests_file
