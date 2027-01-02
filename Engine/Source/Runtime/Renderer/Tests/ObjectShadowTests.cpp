#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/LightGrid.h>
#include <Renderer/RenderView.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowCasterRules.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/ShadowViewConstants.h>
#include <Renderer/StaticShadowCaps.h>
#include <Renderer/VolumeLightmapUploadPlan.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>
#include <string.h>

// 물체별 그림자와 그림자 묶음 시험이다(Docs/Design/Renderer 53.3절 FU3): 필터 번호, 물체별 그림자의
// 해상도·투영·bias·fade·셰이더 데이터, 시전 물체 고르기와 cascade·local에서 빼기, 양면 시전, 품질
// 0, 뒷면 그리기, capture view의 따로 된 atlas, 그림자 view의 View 상수.
using namespace rocks;

namespace object_shadow_tests_file {

using render::RenderInstanceId;
using render::RenderLightDesc;
using render::RenderMaterialId;
using render::ShadowSettings;
using render::ShadowViewKind;
using render::ShadowViewSetup;

constexpr render::RenderSceneId Scene{23, 1, 0};
constexpr render::RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr RenderMaterialId Surface{SlotHandle{0, 1}};
constexpr RenderMaterialId FirstSurface{SlotHandle{1, 1}};
constexpr render::RenderLightmapAtlasId Atlas{SlotHandle{0, 1}};
// 상자(반변 50)의 대각선보다 짧아야 world bounds가 이 구를 그대로 쓴다.
constexpr double MeshRadius = 86.0;

bool Near(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

RenderInstanceId Instance(uint32 index) noexcept {
    return RenderInstanceId{SlotHandle{index, 1}};
}

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.castShadows = true;
    return light;
}

// 시험 물체들을 위에서 비추는 spot이다.
RenderLightDesc Spot() noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Spot;
    light.position = Vec3d(1000.0, 0.0, 600.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 2000.0;
    light.cosOuterCone = 0.3f;
    light.invCosConeDifference = 10.0f;
    light.castShadows = true;
    return light;
}

uint32 InstanceTotal(Span<const render::InstanceBatch> batches) noexcept {
    uint32 count = 0;
    for (const render::InstanceBatch& batch : batches) {
        count += batch.count;
    }

    return count;
}

// 인스턴스 셋(+X 1000 cm, Y가 −300·0·300)을 보는 view 하나다. 광원은 행 0 directional, 행 1 spot.
struct ShadowBench {
    explicit ShadowBench(const renderer_test::TestMaterialOptions& options = {}) noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          surface(allocator, options) {
        renderer.SetMaterialContext(&context.context);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.texCoordCount = 2;
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = MeshRadius;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.horizontalFov = math::HalfPi<double>;
        view.nearPlane = 10.0;
        view.renderSize = IntVec2(1280, 720);
        view.bufferSize = IntVec2(1280, 720);
        view.outputSize = IntVec2(1280, 720);
    }

    // Start가 더하는 첫 인스턴스가 뒷면도 그리는지다.
    bool firstDrawsBackFaces = false;

    bool Start(const uint32 (&extraFlags)[3], render::SceneChangeList changes = {}) noexcept {
        const bool hasFirstSurface = firstSurface != nullptr;
        const render::RenderMaterialAdd materialAdds[] = {
            {Surface, surface.Desc()},
            {FirstSurface, hasFirstSurface ? firstSurface->Desc() : surface.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        render::RenderInstanceAdd adds[3];
        for (uint32 index = 0; index < 3; ++index) {
            render::RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld = Mat4d::Translation(positions[index]);
            desc.sectionMaterials = Span<const RenderMaterialId>(
                hasFirstSurface && index == 0 ? &FirstSurface : &Surface, 1);
            desc.flags |= render::RenderInstanceCastShadow | extraFlags[index];
            desc.drawBackFaces = index == 0 && firstDrawsBackFaces;
            if (isLightmapped) {
                desc.staticLighting.atlas = Atlas;
                desc.staticLighting.texCoordIndex = 1;
            }

            adds[index] = {Instance(index), desc};
        }

        render::RenderLightmapAtlasAdd atlas;
        atlas.id = Atlas;
        atlas.desc.coefficients = render::RenderTextureRef{SlotHandle{7, 1}};
        atlas.desc.width = 64;
        atlas.desc.height = 64;
        if (isLightmapped) {
            changes.lightmapAtlasAdds = Span<const render::RenderLightmapAtlasAdd>(&atlas, 1);
        }

        const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun},
                                                 {render::RenderLightId{SlotHandle{1, 1}}, spot}};
        changes.materialAdds =
            Span<const render::RenderMaterialAdd>(materialAdds, hasFirstSurface ? 2 : 1);
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        changes.lightAdds = lights;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        render::ViewDesc views[] = {view, view};
        views[1].id = render::ViewId{SlotHandle{1, 1}};
        views[1].renderPath = render::RenderPath::Deferred;
        packet.views = Span<const render::ViewDesc>(views, hasDeferredView ? 2 : 1);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // 이 종류와 시전 집합의 그림자 view 수다.
    uint32
    ViewCount(ShadowViewKind kind,
              render::ShadowCasterSet casters = render::ShadowCasterSet::All) const noexcept {
        uint32 count = 0;
        for (const ShadowViewSetup& setup : renderer.Shadows().views) {
            count += setup.kind == kind && setup.casters == casters ? 1u : 0u;
        }

        return count;
    }

    // 한 view의 cascade들이 그리는 인스턴스 수의 합이다.
    uint32 CascadeCasters(uint32 viewIndex) const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        uint32 count = 0;
        for (usize index = 0; index < frame.views.Size(); ++index) {
            const ShadowViewSetup& setup = frame.views[index];
            if (setup.kind == ShadowViewKind::Cascade && setup.viewIndex == viewIndex) {
                count += CasterCount(index);
            }
        }

        return count;
    }

    // 그림자 view 하나가 그리는 인스턴스 수다.
    uint32 CasterCount(usize shadow) const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        const render::ShadowViewBatches& range = frame.ranges[shadow];
        return InstanceTotal(frame.batches.View().Slice(range.depthOffset, range.depthCount)) +
               InstanceTotal(frame.batches.View().Slice(range.materialOffset, range.materialCount));
    }

    // 그림자 view 하나가 그 행의 물체를 그리는가다(위치 전용 깊이 묶음).
    bool DrawsRow(usize shadow, uint32 row) const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        const render::ShadowViewBatches& range = frame.ranges[shadow];
        for (const render::InstanceBatch& batch :
             frame.batches.View().Slice(range.depthOffset, range.depthCount)) {
            for (const uint32 drawn : renderer.InstanceIndices().Slice(batch.offset, batch.count)) {
                if (drawn == row) {
                    return true;
                }
            }
        }

        return false;
    }

    // directional 광원의 view 데이터 칸이다(목록의 첫 광원 — 단 slot 번호는 slot).
    shader::ShaderFloat4 SunCell(usize viewIndex, usize cell) const noexcept {
        return renderer.Views()[viewIndex].lightGrid.forwardLightData[cell];
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    render::Renderer renderer;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::ViewDesc view;
    RenderLightDesc sun = Sun();
    RenderLightDesc spot = Spot();
    Vec3d positions[3] = {Vec3d(1000.0, -300.0, 0.0), Vec3d(1000.0, 0.0, 0.0),
                          Vec3d(1000.0, 300.0, 0.0)};
    // 있으면 첫 인스턴스만 이 머티리얼을 쓴다.
    const renderer_test::TestMaterial* firstSurface = nullptr;
    // 모든 인스턴스가 라이트맵을 갖는가다.
    bool isLightmapped = false;
    // 같은 자리의 Deferred view를 하나 더 두는가다.
    bool hasDeferredView = false;
};

// 칸 하나를 벽돌 하나로 덮은 볼륨 라이트맵이다.
struct OneBrickVolume {
    static constexpr int32 BrickSize = 4;
    static constexpr int32 PaddedSize = BrickSize + 1;
    static constexpr usize TexelCount =
        static_cast<usize>(PaddedSize) * static_cast<usize>(PaddedSize * PaddedSize);
    static constexpr render::RenderVolumeLightmapId Id{SlotHandle{0, 1}};

    bool Add(ShadowBench& bench) noexcept {
        const uint32 ambient = Float3Packed::FromVector(Vec3(1.0f, 1.0f, 1.0f)).bits;
        for (usize texel = 0; texel < TexelCount; ++texel) {
            for (uint32 byte = 0; byte < 4; ++byte) {
                ambientBytes[texel * 4 + byte] = static_cast<uint8>(ambient >> (byte * 8));
                colorBytes[texel * 4 + byte] = 128;
            }

            shadowBytes[texel] = 255;
        }

        render::RenderVolumeLightmapAdd add;
        add.id = Id;
        add.desc.bounds = Box<double>(Vec3d(-1000.0, -1000.0, -1000.0), Vec3d(1.0e4, 1.0e4, 1.0e4));
        add.desc.indirectionDimensions = IntVec3(1, 1, 1);
        add.desc.indirection = Span<const uint8>(indirection, sizeof(indirection));
        add.desc.brickSize = BrickSize;
        add.desc.brickDataDimensions = IntVec3(PaddedSize, PaddedSize, PaddedSize);
        add.desc.ambientVector = {graphics::PixelFormat::RG11B10Ufloat,
                                  Span<const uint8>(ambientBytes, sizeof(ambientBytes))};
        for (render::RenderVolumeLightmapLayer& layer : add.desc.shCoefficients) {
            layer = {graphics::PixelFormat::RGBA8Unorm,
                     Span<const uint8>(colorBytes, sizeof(colorBytes))};
        }

        add.desc.directionalLightShadowing = {graphics::PixelFormat::R8Unorm,
                                              Span<const uint8>(shadowBytes, sizeof(shadowBytes))};
        add.desc.status = &status;
        render::SceneChangeList changes;
        changes.volumeLightmapAdds = Span<const render::RenderVolumeLightmapAdd>(&add, 1);
        if (!bench.Frame(changes)) {
            return false;
        }

        // GPU가 할 올리기를 확정까지 대신한다.
        constexpr render::VolumeLightmapUploadLimits Unlimited{2048, uint64{1} << 30, 65535};
        render::RenderVolumeLightmapTable* const table = bench.renderer.FindVolumeLightmaps(Scene);
        render::VolumeLightmapUploadPlan plan(bench.allocator);
        if (table == nullptr || !table->Plan(Unlimited, plan)) {
            return false;
        }

        table->Commit(plan);
        return status.State() == render::RenderVolumeLightmapState::Ready;
    }

    bool Use(ShadowBench& bench, bool isUsed) noexcept {
        const render::RenderVolumeLightmapUse use{Id, isUsed};
        render::SceneChangeList changes;
        changes.volumeLightmapUses = Span<const render::RenderVolumeLightmapUse>(&use, 1);
        return bench.Frame(changes);
    }

    uint8 indirection[4] = {0, 0, 0, 1};
    uint8 ambientBytes[TexelCount * 4] = {};
    uint8 colorBytes[TexelCount * 4] = {};
    uint8 shadowBytes[TexelCount] = {};
    render::RenderVolumeLightmapStatus status;
};

// 구운 그림자 mask를 채널 0에 가진 Stationary 광원으로 바꾼다.
void MakeStationary(RenderLightDesc& light) noexcept {
    light.mobility = render::RenderLightMobility::Stationary;
    light.castStaticShadows = true;
    light.precomputedValid = true;
    light.shadowMapChannel = 0;
}

constexpr uint32 UnbakedStatic = render::RenderInstanceCastsStaticShadow;
constexpr uint32 BakedStatic = UnbakedStatic | render::RenderInstanceBakedOccluder;

// 품질 1–5는 필터 0·1·2·3·3이다. 물체별 그림자는 512보다 작은 해상도의 두 배마다 한 등급
// 내려가고 3×3이 하한이며, 처음부터 낮은 품질은 그대로다.
TEST(ObjectShadow_FilterFollowsQualityAndResolution) {
    ShadowSettings settings;
    ShadowViewSetup cascade;
    cascade.kind = ShadowViewKind::Cascade;
    cascade.innerResolution = 120;
    const uint32 expected[] = {0, 0, 1, 2, 3, 3, 3};
    for (uint32 quality = 0; quality < 7; ++quality) {
        settings.quality = quality;
        CHECK(render::ShadowFilterOf(cascade, settings) == expected[quality]);
    }

    ShadowViewSetup object;
    object.kind = ShadowViewKind::Object;
    settings.quality = 5;
    object.innerResolution = 512;
    CHECK(render::ShadowFilterOf(object, settings) == 3);
    // 256은 한 등급(5 → 4, 둘 다 5×5), 128은 두 등급이다.
    object.innerResolution = 256;
    CHECK(render::ShadowFilterOf(object, settings) == 3);
    object.innerResolution = 128;
    CHECK(render::ShadowFilterOf(object, settings) == 2);
    object.innerResolution = 16;
    CHECK(render::ShadowFilterOf(object, settings) == 2);
    settings.quality = 4;
    object.innerResolution = 256;
    CHECK(render::ShadowFilterOf(object, settings) == 2);
    settings.quality = 2;
    object.innerResolution = 16;
    CHECK(render::ShadowFilterOf(object, settings) == 1);
}

// 원하는 해상도 d의 안쪽은 2^(⌈log2 d⌉ − 1)이고 상한(2048 − 8)과 광원 배율을 지킨다. 아주 작은
// 물체는 그림자가 없다.
TEST(ObjectShadow_Resolution) {
    const ShadowSettings settings;
    const auto inner = [&](double texels, float scale) noexcept {
        return render::ComputeObjectShadowResolution(texels / settings.texelsPerPixel, scale,
                                                     settings)
            .innerResolution;
    };
    CHECK(inner(250.5, 1.0f) == 128);
    CHECK(inner(257.5, 1.0f) == 256);
    CHECK(inner(1.0e6, 1.0f) == 1024);
    // 배율 2는 상한 앞, 0.5는 상한 뒤에 곱한다: 2040 × 0.5 = 1020 → 512.
    CHECK(inner(250.5, 2.0f) == 256);
    CHECK(inner(1.0e6, 0.5f) == 512);
    const render::LocalShadowResolution tiny =
        render::ComputeObjectShadowResolution(1.0, 1.0f, settings);
    CHECK(tiny.innerResolution == 0 && tiny.fadeAlpha == 0.0f);
    CHECK(render::ComputeObjectShadowResolution(400.0, 1.0f, settings).fadeAlpha == 1.0f);
}

// 물체가 받는 정적 그림자(30.6.6절 RS7e2c)는 배율 0.5를 상한 뒤에 곱하고, 곱한 해상도가 16부터
// 옅어져 8에서 없어진다. 자기 그림자는 64와 32다.
TEST(ObjectShadow_PreshadowResolution) {
    ShadowSettings settings;
    settings.objectPreshadowResolutionFactor = 0.5f;
    const auto resolve = [&](double texels, float scale = 1.0f) noexcept {
        return render::ComputePreshadowResolution(texels / settings.texelsPerPixel, scale,
                                                  settings);
    };
    CHECK(resolve(1.0e6).innerResolution == 512 && resolve(1.0e6).fadeAlpha == 1.0f);
    // 자기 그림자가 없어진 물체다.
    CHECK(render::ComputeObjectShadowResolution(31.0 / settings.texelsPerPixel, 1.0f, settings)
              .innerResolution == 0);
    CHECK(resolve(31.0).innerResolution == 8);
    CHECK(resolve(31.0).fadeAlpha > 0.9f && resolve(31.0).fadeAlpha < 1.0f);
    CHECK(resolve(33.0).fadeAlpha == 1.0f);
    CHECK(resolve(20.0).fadeAlpha > 0.0f && resolve(20.0).fadeAlpha < resolve(31.0).fadeAlpha);
    CHECK(resolve(15.9).innerResolution == 0 && resolve(15.9).fadeAlpha == 0.0f);
    // 광원의 해상도 배율도 기준에 든다.
    CHECK(resolve(31.0, 0.5f).innerResolution == 0 && resolve(15.9, 2.0f).innerResolution == 8);
}

// 물체 구를 덮는 정사각 직교 투영이다: 구의 양 끝이 테두리를 뺀 tile의 끝, 깊이 0..1. bias와 셰이더
// 데이터(칸 6·7)는 53.3절 식이다.
TEST(ObjectShadow_SetupAndShaderData) {
    ShadowSettings settings;
    const RenderLightDesc sun = Sun();
    render::LocalShadowResolution resolution;
    resolution.innerResolution = 128;
    resolution.fadeAlpha = 0.5f;
    const Vec3d center(400.0, -20.0, 60.0);
    ShadowViewSetup setup =
        render::MakeObjectShadow(sun, 3, 2, 17, center, 100.0, resolution, true, settings);
    CHECK(setup.kind == ShadowViewKind::Object && setup.lightRow == 3 && setup.index == 2);
    CHECK(setup.casterRow == 17 && setup.selfShadowOnly && setup.fadeAlpha == 0.5f);
    CHECK(setup.innerResolution == 128 && setup.tileResolution == 128 + 2 * render::ShadowBorder);
    const double edge = 128.0 / (128.0 + 2.0 * render::ShadowBorder);
    CHECK(Near(render::ShadowClipOf(setup, center + setup.axisX * 100.0).x, edge));
    CHECK(Near(render::ShadowClipOf(setup, center - setup.axisY * 100.0).y, -edge));
    const double front = render::ShadowClipOf(setup, center - setup.axisZ * 100.0).z;
    const double back = render::ShadowClipOf(setup, center + setup.axisZ * 100.0).z;
    CHECK(Near(math::Abs(back - front), 1.0));
    // 10 / 200 × 100 / 128 × 0.5, 기울기는 × 3 × shadowSlopeBias다.
    CHECK(Near(setup.depthBias, 0.01953125));
    CHECK(Near(setup.slopeBias, 0.01953125 * 3.0 * sun.shadowSlopeBias));
    // 해상도가 아주 낮으면 0.1에서 자른다.
    render::LocalShadowResolution coarse = resolution;
    coarse.innerResolution = 4;
    CHECK(Near(
        render::MakeObjectShadow(sun, 0, 0, 0, center, 100.0, coarse, false, settings).depthBias,
        0.1));

    setup.placed = true;
    shader::ShaderFloat4 data[render::ShadowViewFloat4Count];
    render::PackShadowViewData(setup, sun, settings, Vec3d(0.0, 0.0, 0.0), 1024, data);
    // directional 1 + (3 − 필터 2) = 2, 깊이 1/200, 전이 배율 60 ÷ (2 × shadowBias).
    CHECK(data[6].x == 2.0f && Near(data[6].z, 1.0 / 200.0));
    CHECK(Near(data[6].w, 60.0 / (2.0 * sun.shadowBias), 1.0e-5));
    // 받는 거리 32768: (32768 − 200) / 200에서 물체 길이만큼 사라진다.
    CHECK(Near(data[7].x, 162.84, 1.0e-5) && Near(data[7].y, 1.0));
    CHECK(data[7].z == 1.0f && data[7].w == 0.5f);
    // 받는 쪽 표지: 0 모두, 1 자기만, 2 구운 mask가 없는 화소만이다.
    setup.selfShadowOnly = false;
    render::PackShadowViewData(setup, sun, settings, Vec3d(0.0, 0.0, 0.0), 1024, data);
    CHECK(data[7].z == 0.0f);
    setup.casters = render::ShadowCasterSet::Baked;
    render::PackShadowViewData(setup, sun, settings, Vec3d(0.0, 0.0, 0.0), 1024, data);
    CHECK(data[7].z == 2.0f);

    // local은 −d다.
    settings.quality = 1;
    ShadowViewSetup spot = render::MakeSpotShadow(Spot(), 0, 248, 1.0f, settings);
    spot.placed = true;
    render::PackShadowViewData(spot, Spot(), settings, Vec3d(0.0, 0.0, 0.0), 1024, data);
    CHECK(data[6].x == -3.0f);
}

// 그린 물체가 받지 않는 preshadow는 깊이 bias와 전이 폭이 없다. 있으면 물체의 광원 쪽 끝이 그늘
// 속에서도 해를 받는다. 해상도를 낮춘 뒤 bias를 다시 구해도 0이다. 그린 물체도 받으면 자기 그림자와
// 같은 값이다.
TEST(ObjectShadow_PreshadowBiasFollowsReceivers) {
    const ShadowSettings settings;
    const RenderLightDesc sun = Sun();
    render::LocalShadowResolution resolution;
    resolution.innerResolution = 64;
    resolution.fadeAlpha = 0.5f;
    const Vec3d center(400.0, -20.0, 60.0);
    ShadowViewSetup own =
        render::MakeObjectShadow(sun, 3, 2, 17, center, 100.0, resolution, false, settings);
    ShadowViewSetup setup =
        render::MakePreshadow(sun, 3, 2, 17, center, 100.0, resolution, false, settings);
    ShadowViewSetup received =
        render::MakePreshadow(sun, 3, 2, 17, center, 100.0, resolution, true, settings);
    CHECK(setup.kind == ShadowViewKind::Object && setup.casterRow == 17 && setup.lightRow == 3);
    CHECK(setup.casters == render::ShadowCasterSet::Baked && setup.forMaskedViews);
    CHECK(!setup.selfShadowOnly && setup.fadeAlpha == 0.5f && setup.innerResolution == 64);
    CHECK(own.depthBias > 0.0f && own.slopeBias > 0.0f);
    CHECK(setup.depthBias == 0.0f && setup.slopeBias == 0.0f);
    CHECK(received.casters == render::ShadowCasterSet::Baked && received.forMaskedViews);
    CHECK(received.depthBias == own.depthBias && received.slopeBias == own.slopeBias);

    own.innerResolution = 8;
    setup.innerResolution = 8;
    received.innerResolution = 8;
    render::ApplyShadowResolution(sun, settings, own);
    render::ApplyShadowResolution(sun, settings, setup);
    render::ApplyShadowResolution(sun, settings, received);
    CHECK(own.depthBias > 0.0f);
    CHECK(setup.depthBias == 0.0f && setup.slopeBias == 0.0f);
    CHECK(received.depthBias == own.depthBias && received.slopeBias == own.slopeBias);

    CHECK(Near(render::ShadowTransitionScale(setup, sun, settings), 1.0e5));
    const double ownTransition = render::ShadowTransitionScale(own, sun, settings);
    CHECK(ownTransition < 1.0e3);
    CHECK(render::ShadowTransitionScale(received, sun, settings) == ownTransition);
}

// 받는 거리는 max(반지름 × 배율, 하한)이다. 거리가 물체 길이보다 짧으면 물체 뒤끝에서 자른다.
TEST(ObjectShadow_CastDistanceFade) {
    ShadowSettings settings;
    settings.objectCastDistanceMin = 0.0f;
    const render::ObjectShadowFade scaled = render::ComputeObjectShadowFade(100.0, settings);
    CHECK(Near(scaled.start, 3.0) && Near(scaled.inverseLength, 1.0));
    settings.objectCastDistanceScale = 3.0f;
    const render::ObjectShadowFade shortFade = render::ComputeObjectShadowFade(100.0, settings);
    CHECK(Near(shortFade.start, 1.0) && Near(shortFade.inverseLength, 2.0));
    settings.objectCastDistanceScale = 1.5f;
    const render::ObjectShadowFade cut = render::ComputeObjectShadowFade(100.0, settings);
    CHECK(cut.start == 1.0 && cut.inverseLength > 1.0e5);
}

// inset(행 1)·자기 전용(행 2) 물체는 자기 그림자 view를 하나씩 받고 cascade에서 빠진다. spot은
// inset만 그린다. 광원 데이터는 cascade 뒤에 물체를 잇고, base 묶음은 자기 전용만 표지한다.
TEST(ObjectShadow_CasterSelection) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    REQUIRE(bench.Start(
        {0, render::RenderInstanceCastInsetShadow, render::RenderInstanceSelfShadowOnly}));
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    REQUIRE(shadows.groups.Size() == 1 && shadows.views.Size() == 4u + 2u + 1u);
    uint32 cascadeCasters = 0;
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(shadows.views[index].kind == ShadowViewKind::Cascade);
        CHECK(bench.CasterCount(index) <= 1);
        cascadeCasters += bench.CasterCount(index);
    }

    CHECK(cascadeCasters > 0);
    bool inset = false;
    bool selfOnly = false;
    for (uint32 index = 4; index < 6; ++index) {
        const ShadowViewSetup& object = shadows.views[index];
        REQUIRE(object.kind == ShadowViewKind::Object && object.placed);
        CHECK(object.index == index - 4 && object.lightRow == 0);
        CHECK(Near(object.halfWidth, MeshRadius) && bench.CasterCount(index) == 1);
        inset = inset || (object.casterRow == 1 && !object.selfShadowOnly);
        selfOnly = selfOnly || (object.casterRow == 2 && object.selfShadowOnly);
    }

    CHECK(inset && selfOnly);
    CHECK(shadows.views[6].kind == ShadowViewKind::Spot && bench.CasterCount(6) == 2);

    const shader::ShaderFloat4 cell = bench.SunCell(0, 6);
    REQUIRE(cell.y == 4.0f && bench.SunCell(0, 8).x == 2.0f);
    const usize base = static_cast<usize>(cell.x);
    for (uint32 index = 0; index < 2; ++index) {
        const usize at = base + (4u + index) * render::ShadowViewFloat4Count;
        CHECK(bench.SunCell(0, at + 6).x >= 1.0f);
        CHECK((bench.SunCell(0, at + 7).z == 1.0f) == shadows.views[4 + index].selfShadowOnly);
    }

    uint32 marked = 0;
    for (const render::InstanceBatch& batch : bench.renderer.Views()[0].baseBatches) {
        marked += batch.selfShadowOnly ? batch.count : 0u;
    }

    CHECK(marked == 1);

    // 물체별 그림자를 끄면 그 물체들은 cascade에 돌아오지 않고 그림자 view만 없어진다(UE와 같다).
    render::RendererSystemSettings settings;
    settings.shadows.perObject = false;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(shadows.views.Size() == 4u + 1u && bench.SunCell(0, 8).x == 0.0f);

    // 상한을 넘은 물체는 센다. 품질 0은 그림자를 모두 끈다.
    settings.shadows.perObject = true;
    settings.shadows.maxObjects = 1;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(shadows.views.Size() == 4u + 1u + 1u && shadows.droppedObjects == 1);
    settings.shadows.quality = 0;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(shadows.views.IsEmpty() && shadows.batches.IsEmpty());
    CHECK(bench.SunCell(0, 6).y == 0.0f && bench.SunCell(0, 8).x == 0.0f);
}

// 구운 mask를 읽는 Stationary 태양은 구운 그림자가 없는 물체마다 그림자를 만들고 CSM에서
// 뺀다(30.6.6절 RS7e2c). 거리 상한 이상이거나 속성을 끄면 만들지 않는다.
TEST(ObjectShadow_StationarySunShadowsUnbakedObjects) {
    constexpr double SunDistance = 6000.0;
    constexpr double FarSunDistance = 8000.0;
    struct Case {
        double distance;
        bool isInset;
        bool isShadowed;
    };

    for (const Case& test : {Case{SunDistance, true, true}, Case{SunDistance, false, false},
                             Case{FarSunDistance, true, false}}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        MakeStationary(bench.sun);
        bench.sun.dynamicShadowDistance = test.distance;
        bench.sun.insetShadowsForMovableObjects = test.isInset;
        REQUIRE(bench.Start({0, BakedStatic, 0}));
        const uint32 expected = test.isShadowed ? 2u : 0u;
        CHECK(bench.ViewCount(ShadowViewKind::Object) == expected);
        // 물체가 CSM 안에 있어 받는 정적 그림자는 만들지 않는다.
        CHECK(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) == 0);
        CHECK(bench.SunCell(0, 8).x == static_cast<float>(expected));
        const render::ShadowFrame& shadows = bench.renderer.Shadows();
        uint32 cascades = 0;
        bool drawsBaked = false;
        for (usize index = 0; index < shadows.views.Size(); ++index) {
            const ShadowViewSetup& setup = shadows.views[index];
            if (setup.kind == ShadowViewKind::Cascade) {
                ++cascades;
                // 물체별 그림자를 받은 두 물체만 빠지고 구운 물체는 남는다.
                CHECK(setup.forMaskedViews && (!test.isShadowed || (!bench.DrawsRow(index, 0) &&
                                                                    !bench.DrawsRow(index, 2))));
                drawsBaked = drawsBaked || bench.DrawsRow(index, 1);
            } else if (setup.kind == ShadowViewKind::Object) {
                CHECK(setup.forMaskedViews && setup.placed && !setup.selfShadowOnly);
                CHECK(setup.casterRow != 1 && bench.CasterCount(index) == 1);
            }
        }

        CHECK(cascades > 0 && drawsBaked);
    }
}

// 구운 가림 표지만 바꾸면(Ignis 14.8.12절) 그 프레임에 바로 물체가 구운 쪽과 굽지 않은 쪽을 옮겨
// 간다. 한쪽만 바뀌면 그림자가 두 번 곱해지거나 사라진다.
TEST(ObjectShadow_FlagUpdateMovesCasterBetweenSets) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    MakeStationary(bench.sun);
    MakeStationary(bench.spot);
    bench.sun.dynamicShadowDistance = 6000.0;
    bench.sun.insetShadowsForMovableObjects = true;
    // 라이트맵이 없는 행 2가 구운 쪽 spot 그림자를 받는다.
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    const auto isDrawnBy = [&bench](ShadowViewKind kind, render::ShadowCasterSet casters,
                                    uint32 row) noexcept {
        const render::ShadowFrame& shadows = bench.renderer.Shadows();
        bool isDrawn = false;
        for (usize index = 0; index < shadows.views.Size(); ++index) {
            const ShadowViewSetup& setup = shadows.views[index];
            isDrawn = isDrawn || (setup.kind == kind && setup.casters == casters &&
                                  bench.DrawsRow(index, row));
        }

        return isDrawn;
    };
    using Casters = render::ShadowCasterSet;
    constexpr uint32 Changed = 0;
    for (const bool isBaked : {false, true, false}) {
        render::RenderInstanceFlagsUpdate update;
        update.id = Instance(Changed);
        update.flags = render::RenderInstanceDesc{}.flags | render::RenderInstanceCastShadow |
                       (isBaked ? BakedStatic : 0u);
        render::SceneChangeList changes;
        changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(&update, 1);
        REQUIRE(bench.Frame(changes));
        CHECK(isDrawnBy(ShadowViewKind::Spot, Casters::Baked, Changed) == isBaked);
        CHECK(isDrawnBy(ShadowViewKind::Spot, Casters::Unbaked, Changed) == !isBaked);
        CHECK(bench.ViewCount(ShadowViewKind::Object) == (isBaked ? 1u : 2u));
    }
}

// 물체가 CSM 밖에 있으면 구운 물체들이 그 물체에 드리우는 그림자를 따로 그린다.
TEST(ObjectShadow_PreshadowBeyondCascades) {
    constexpr double SunDistance = 500.0;
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    MakeStationary(bench.sun);
    bench.sun.dynamicShadowDistance = SunDistance;
    // 구운 물체는 행 0 위에 있다. 행 2 위에는 아무것도 없다.
    bench.positions[1] = Vec3d(1000.0, -300.0, 300.0);
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    CHECK(bench.ViewCount(ShadowViewKind::Object) == 2);
    REQUIRE(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) == 2);
    CHECK(bench.SunCell(0, 8).x == 4.0f);
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    const usize base = static_cast<usize>(bench.SunCell(0, 6).x);
    usize packed = 0;
    for (usize index = 0; index < shadows.views.Size(); ++index) {
        const ShadowViewSetup& setup = shadows.views[index];
        if (setup.kind != ShadowViewKind::Cascade && setup.kind != ShadowViewKind::Object) {
            continue;
        }

        const usize at = base + packed++ * render::ShadowViewFloat4Count;
        if (setup.kind != ShadowViewKind::Object) {
            continue;
        }

        const bool isPreshadow = setup.casters == render::ShadowCasterSet::Baked;
        CHECK(setup.forMaskedViews && setup.placed);
        CHECK(bench.SunCell(0, at + 7).z == (isPreshadow ? 2.0f : 0.0f));
        if (isPreshadow) {
            CHECK(bench.CasterCount(index) == (setup.casterRow == 0 ? 1u : 0u));
        }
    }

    // 상한은 물체를 센다. 두 view를 함께 넣거나 함께 뺀다.
    render::RendererSystemSettings settings;
    settings.shadows.maxObjects = 1;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(bench.SunCell(0, 8).x == 2.0f && shadows.droppedObjects == 1);
}

// 자기 그림자가 사라질 만큼 작은 물체도 구운 물체들의 그림자는 받는다. 상한도 그대로 쓴다.
TEST(ObjectShadow_PreshadowOutlivesOwnShadow) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    MakeStationary(bench.sun);
    bench.sun.dynamicShadowDistance = 0.0;
    bench.positions[1] = Vec3d(1000.0, -300.0, 300.0);
    // 자기 그림자의 기준만 올려 모든 물체의 자기 그림자를 없앤다.
    constexpr uint32 AboveEveryObject = 16384;
    render::RendererSystemSettings settings;
    settings.shadows.minResolution = AboveEveryObject;
    settings.shadows.fadeResolution = AboveEveryObject;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    CHECK(bench.ViewCount(ShadowViewKind::Object) == 0);
    CHECK(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) == 2);
    CHECK(bench.SunCell(0, 8).x == 2.0f);
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    for (usize index = 0; index < shadows.views.Size(); ++index) {
        CHECK(bench.CasterCount(index) == (shadows.views[index].casterRow == 0 ? 1u : 0u));
    }

    settings.shadows.maxObjects = 1;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(bench.SunCell(0, 8).x == 1.0f && shadows.droppedObjects == 1);

    // 정적 그림자의 기준도 넘지 못하면 아무것도 없고 상한도 쓰지 않는다.
    settings.shadows.objectPreshadowMinResolution = AboveEveryObject;
    settings.shadows.objectPreshadowFadeResolution = AboveEveryObject;
    bench.renderer.SetSystemSettings(settings);
    REQUIRE(bench.Frame(render::SceneChangeList{}));
    CHECK(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) == 0);
    CHECK(bench.SunCell(0, 8).x == 0.0f && shadows.droppedObjects == 0);
}

// 볼륨 라이트맵에서 한 점 그림자를 읽는 물체에는 정적 그림자를 따로 그리지 않는다(30.6.10절
// RS7e4c). 볼륨이 꺼져 있거나, 광원의 채널이 0이 아니거나, 표지가 없으면 그린다. 물체가 드리우는
// 그림자는 그대로다. 남은 정적 그림자는 구운 물체도 스스로 받을 수 있을 때만 bias를 쓴다.
TEST(ObjectShadow_SingleSampleSkipsPreshadow) {
    constexpr double SunDistance = 500.0;
    for (const int32 channel : {0, 1}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        MakeStationary(bench.sun);
        bench.sun.shadowMapChannel = channel;
        bench.sun.dynamicShadowDistance = SunDistance;
        REQUIRE(bench.Start({render::RenderInstanceSingleSampleStationaryShadow, BakedStatic, 0}));
        OneBrickVolume volume;
        REQUIRE(volume.Add(bench));
        const auto preshadows = [&bench]() noexcept {
            return bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked);
        };
        const auto isBiased = [&bench](bool expected) noexcept {
            for (const ShadowViewSetup& setup : bench.renderer.Shadows().views) {
                if (setup.kind == ShadowViewKind::Object &&
                    setup.casters == render::ShadowCasterSet::Baked &&
                    (setup.castersReceive != expected || (setup.depthBias > 0.0f) != expected)) {
                    return false;
                }
            }

            return true;
        };
        REQUIRE(bench.Frame(render::SceneChangeList{}));
        CHECK((preshadows() == 2 && isBiased(true)));
        CHECK((bench.renderer.Views()[0].constants.viewFlags & render::ViewFlagBakedLighting) == 0);
        REQUIRE(volume.Use(bench, true));
        CHECK((preshadows() == (channel == 0 ? 1u : 2u) && isBiased(channel != 0)));
        CHECK(bench.ViewCount(ShadowViewKind::Object) == 2);
        CHECK((bench.renderer.Views()[0].constants.viewFlags & render::ViewFlagBakedLighting) != 0);
        REQUIRE(volume.Use(bench, false));
        CHECK((preshadows() == 2 && isBiased(true)));
        CHECK((bench.renderer.Views()[0].constants.viewFlags & render::ViewFlagBakedLighting) == 0);
    }
}

// 물도 볼륨에서 한 점 그림자를 읽고 반투명은 물체 그림자를 받지 않으므로, 둘 다 표지가 있으면 정적
// 그림자를 따로 그리지 않는다(30.7.10절 RS7e5b).
TEST(ObjectShadow_SingleSampleSkipsPreshadowForWaterAndTranslucent) {
    renderer_test::TestMaterialOptions water;
    water.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    renderer_test::TestMaterialOptions translucent;
    translucent.blendMode = BlendMode::Translucent;
    for (const renderer_test::TestMaterialOptions& options : {water, translucent}) {
        ShadowBench bench(options);
        REQUIRE(bench.surface.ready);
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        MakeStationary(bench.sun);
        bench.sun.dynamicShadowDistance = 500.0;
        REQUIRE(bench.Start({render::RenderInstanceSingleSampleStationaryShadow, BakedStatic, 0}));
        const uint32 before =
            bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked);
        CHECK(before == 2);
        OneBrickVolume volume;
        REQUIRE((volume.Add(bench) && volume.Use(bench, true)));
        CHECK(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) ==
              before - 1);
    }
}

// 광원의 cascade 수가 0이면 거리가 있어도 CSM이 없다. 물체는 가까이 있어도 정적 그림자를 따로
// 받는다.
TEST(ObjectShadow_PreshadowWithoutCascades) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    MakeStationary(bench.sun);
    bench.sun.dynamicShadowDistance = 6000.0;
    bench.sun.dynamicShadowCascades = 0;
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    CHECK(bench.ViewCount(ShadowViewKind::Cascade) == 0);
    CHECK(bench.ViewCount(ShadowViewKind::Object) == 2);
    CHECK(bench.ViewCount(ShadowViewKind::Object, render::ShadowCasterSet::Baked) == 2);
    CHECK(bench.SunCell(0, 8).x == 4.0f);
}

// 그림자가 화면에 닿지 않는 물체는 더 가까워도 상한을 쓰지 않는다. 빛 방향으로 화면을 지나면
// 카메라 뒤의 물체도 그림자를 만든다.
TEST(ObjectShadow_CapCountsVisibleShadows) {
    for (const bool towardsView : {false, true}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        render::RendererSystemSettings settings;
        settings.shadows.maxObjects = 1;
        bench.renderer.SetSystemSettings(settings);
        bench.positions[0] = Vec3d(-400.0, 0.0, 0.0);
        if (towardsView) {
            // direction은 광원 쪽이다. 빛이 +X로 나아간다.
            bench.sun.direction = Vec3d(-1.0, 0.0, 0.0);
            bench.sun.tangent = Vec3d(0.0, 1.0, 0.0);
        }

        REQUIRE(bench.Start(
            {render::RenderInstanceCastInsetShadow, render::RenderInstanceCastInsetShadow, 0}));
        const render::ShadowFrame& shadows = bench.renderer.Shadows();
        REQUIRE(bench.ViewCount(ShadowViewKind::Object) == 1);
        for (const ShadowViewSetup& setup : shadows.views) {
            CHECK(setup.kind != ShadowViewKind::Object ||
                  setup.casterRow == (towardsView ? 0u : 1u));
        }

        CHECK(shadows.droppedObjects == (towardsView ? 1u : 0u));
    }
}

// 비스듬한 빛이 화면을 비켜 가면 상한을 쓰지 않는다. 그림자가 지나는 길을 감싼 상자는 화면에
// 닿는다.
TEST(ObjectShadow_CapSkipsSlantedShadows) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    render::RendererSystemSettings settings;
    settings.shadows.maxObjects = 1;
    bench.renderer.SetSystemSettings(settings);
    // 카메라 뒤 왼쪽의 물체에서 빛이 더 왼쪽 앞으로 나아간다. direction은 광원 쪽이다.
    bench.positions[0] = Vec3d(-400.0, -400.0, 0.0);
    bench.sun.direction = Vec3d(-1.0, 4.0, 0.0).NormalizedOr(Vec3d(0.0, 1.0, 0.0));
    bench.sun.tangent = Vec3d(0.0, 0.0, 1.0);
    REQUIRE(bench.Start(
        {render::RenderInstanceCastInsetShadow, render::RenderInstanceCastInsetShadow, 0}));
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    REQUIRE(bench.ViewCount(ShadowViewKind::Object) == 1);
    for (const ShadowViewSetup& setup : shadows.views) {
        CHECK(setup.kind != ShadowViewKind::Object || setup.casterRow == 1u);
    }

    CHECK(shadows.droppedObjects == 0u);
}

// atlas가 모자라 먼 cascade를 빼면 남은 cascade의 끝에서 구운 값으로 넘어간다.
TEST(ObjectShadow_DroppedCascadesFallBackToMask) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    render::RendererSystemSettings settings;
    settings.shadows.atlasMaxSize = render::ShadowAtlasMinSize;
    // 단마다 atlas를 가득 채우는 크기까지만 내릴 수 있다.
    settings.shadows.minResolution = render::ShadowAtlasMinSize - 2 * render::ShadowBorder;
    bench.renderer.SetSystemSettings(settings);
    MakeStationary(bench.sun);
    bench.sun.dynamicShadowDistance = 6000.0;
    bench.sun.insetShadowsForMovableObjects = false;
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    double end = 0.0;
    uint32 placed = 0;
    for (const ShadowViewSetup& setup : shadows.views) {
        if (setup.kind == ShadowViewKind::Cascade && setup.placed) {
            ++placed;
            end = math::Max(end, setup.cascade.splitFar);
        }
    }

    REQUIRE(placed == 1 && bench.ViewCount(ShadowViewKind::Cascade) > 1);
    REQUIRE(end < bench.sun.dynamicShadowDistance);
    const render::ShadowDistanceFade fade = render::MakeShadowDistanceFade(
        end, static_cast<double>(bench.sun.shadowDistanceFadeoutFraction));
    CHECK(bench.SunCell(0, 7).x == static_cast<float>(fade.scale) &&
          bench.SunCell(0, 7).y == static_cast<float>(fade.offset));
}

// mask를 읽지 않는 view는 물체별 그림자를 받지 않고 그 물체를 자기 CSM에 그린다.
TEST(ObjectShadow_StationaryObjectsArePerView) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    bench.hasDeferredView = true;
    MakeStationary(bench.sun);
    bench.sun.dynamicShadowDistance = 6000.0;
    bench.positions[1] = Vec3d(-50000.0, 0.0, 0.0);
    REQUIRE(bench.Start({0, BakedStatic, 0}));
    REQUIRE(bench.renderer.Views().Size() == 2);
    CHECK(bench.ViewCount(ShadowViewKind::Object) == 2);
    CHECK(bench.SunCell(0, 8).x == 2.0f && bench.SunCell(1, 8).x == 0.0f);
    // 구운 물체는 카메라 뒤에 있다. 움직이는 두 물체는 Deferred view의 CSM에만 있다.
    CHECK(bench.CascadeCasters(0) == 0 && bench.CascadeCasters(1) > 0);
}

// 라이트맵 인스턴스가 있는 장면의 view만 구운 조명 표지와 capture 평균 행을 갖는다(30.6.8절 RS7e3).
TEST(ObjectShadow_BakedLightingFlagFollowsLightmaps) {
    for (const bool isLightmapped : {false, true}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.hasDeferredView = true;
        bench.isLightmapped = isLightmapped;
        REQUIRE(bench.Start({0, 0, 0}));
        REQUIRE(bench.renderer.Views().Size() == 2);
        for (const render::RenderViewResult& result : bench.renderer.Views()) {
            CHECK(((result.constants.viewFlags & render::ViewFlagBakedLighting) != 0) ==
                  isLightmapped);
            // capture가 없으면 평균 행도 없다.
            CHECK(result.lightGrid.reflectionBrightnessRows == 0);
        }
    }
}

// 구운 mask를 읽는 local 광원은 구운 물체를 다른 타일에 그린다. mask 없이 받는 물체가 없으면 그
// 타일을 만들지 않는다.
TEST(ObjectShadow_LocalSplitsBakedCasters) {
    constexpr usize SpotData = render::ForwardLightFloat4Count;
    constexpr uint32 StaticCasters = render::ForwardLightFlagStaticCasters;
    const auto hasStaticCasters = [](const ShadowBench& bench, usize viewIndex) noexcept {
        return (static_cast<uint32>(bench.SunCell(viewIndex, SpotData + 5).z) & StaticCasters) != 0;
    };
    for (const bool isLightmapped : {false, true}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        bench.isLightmapped = isLightmapped;
        MakeStationary(bench.spot);
        REQUIRE(bench.Start({0, BakedStatic, UnbakedStatic}));
        CHECK(bench.ViewCount(ShadowViewKind::Spot) == 0);
        REQUIRE(bench.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Unbaked) == 1);
        CHECK(bench.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Baked) ==
              (isLightmapped ? 0u : 1u));
        const render::ShadowFrame& shadows = bench.renderer.Shadows();
        for (usize index = 0; index < shadows.views.Size(); ++index) {
            const ShadowViewSetup& setup = shadows.views[index];
            if (setup.kind == ShadowViewKind::Spot) {
                CHECK(setup.placed);
                CHECK(bench.CasterCount(index) ==
                      (setup.casters == render::ShadowCasterSet::Baked ? 1u : 2u));
            }
        }

        // 수는 앞 타일만 센다.
        CHECK(bench.SunCell(0, SpotData + 6).y == 1.0f);
        CHECK(hasStaticCasters(bench, 0) == !isLightmapped);
    }

    // 화면에 보이지 않는 물체는 받는 쪽이 아니다(드리우는 쪽으로는 센다).
    ShadowBench hidden;
    REQUIRE(hidden.surface.ready);
    hidden.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    for (Vec3d& position : hidden.positions) {
        position.x = -1000.0;
    }

    hidden.spot.position.x = 0.0;
    MakeStationary(hidden.spot);
    REQUIRE(hidden.Start({0, BakedStatic, 0}));
    CHECK(hidden.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Unbaked) == 1);
    CHECK(hidden.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Baked) == 0);

    // mask를 읽지 않는 view가 함께 있으면 두 타일이 모두 있어야 한다.
    ShadowBench both;
    REQUIRE(both.surface.ready);
    both.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
    both.isLightmapped = true;
    both.hasDeferredView = true;
    MakeStationary(both.spot);
    REQUIRE(both.Start({0, BakedStatic, 0}));
    CHECK(both.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Baked) == 1);
    CHECK(hasStaticCasters(both, 0) && hasStaticCasters(both, 1));

    // mask를 읽는 view가 없으면 나누지 않는다.
    ShadowBench whole;
    REQUIRE(whole.surface.ready);
    whole.renderer.SetStaticShadowCaps(render::StaticShadowCaps{false, false});
    MakeStationary(whole.spot);
    REQUIRE(whole.Start({0, BakedStatic, 0}));
    CHECK(whole.ViewCount(ShadowViewKind::Spot) == 1 && !hasStaticCasters(whole, 0));
}

// 라이트맵을 가진 반투명은 mask 대신 local 광원의 정적 타일을 읽으므로(반투명 조명 볼륨, PerVertex
// 정점) 타일을 남긴다. 라이트맵을 가진 물은 mask를 읽는다(30.7.10절 RS7e5b).
TEST(ObjectShadow_LightmappedTranslucentKeepsLocalStaticTiles) {
    for (const bool isTranslucent : {true, false}) {
        SystemAllocator allocator;
        renderer_test::TestMaterialOptions options;
        options.blendMode = isTranslucent ? BlendMode::Translucent : BlendMode::Opaque;
        options.shadingModels =
            1u << static_cast<uint32>(isTranslucent ? ShadingModel::DefaultLit
                                                    : ShadingModel::SingleLayerWater);
        renderer_test::TestMaterial first(allocator, options);
        REQUIRE(first.ready);
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.firstSurface = &first;
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{true, false});
        bench.isLightmapped = true;
        MakeStationary(bench.spot);
        REQUIRE(bench.Start({0, BakedStatic, UnbakedStatic}));
        CHECK(bench.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Unbaked) == 1);
        CHECK(bench.ViewCount(ShadowViewKind::Spot, render::ShadowCasterSet::Baked) ==
              (isTranslucent ? 1u : 0u));
    }
}

// 게임에서 굽지 않은 그림자의 미리 보기를 끄면 정적 물체의 그림자가 빠진다.
TEST(ObjectShadow_UnbuiltPreviewOffSkipsStaticCasters) {
    for (const bool isBuilt : {false, true}) {
        ShadowBench bench;
        REQUIRE(bench.surface.ready);
        bench.renderer.SetStaticShadowCaps(render::StaticShadowCaps{false, false});
        render::RendererSystemSettings settings;
        settings.shadows.unbuilt.previewInGame = false;
        bench.renderer.SetSystemSettings(settings);
        MakeStationary(bench.spot);
        bench.spot.precomputedValid = isBuilt;
        bench.spot.inGameScene = true;
        REQUIRE(bench.Start({0, BakedStatic, UnbakedStatic}));
        const render::ShadowFrame& shadows = bench.renderer.Shadows();
        REQUIRE(bench.ViewCount(ShadowViewKind::Spot) == 1);
        for (usize index = 0; index < shadows.views.Size(); ++index) {
            if (shadows.views[index].kind == ShadowViewKind::Spot) {
                CHECK(bench.CasterCount(index) == (isBuilt ? 2u : 1u));
            }
        }
    }
}

// 양면 시전은 그림자 묶음의 cull만 끈다.
TEST(ObjectShadow_TwoSidedCasters) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    REQUIRE(bench.Start({render::RenderInstanceCastShadowTwoSided, 0, 0}));
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    REQUIRE(shadows.views.Size() == 4u + 1u);
    const render::ShadowViewBatches& range = shadows.ranges[4];
    REQUIRE(range.materialCount == 0);
    uint32 twoSided = 0;
    uint32 oneSided = 0;
    for (const render::InstanceBatch& batch :
         shadows.batches.View().Slice(range.depthOffset, range.depthCount)) {
        (batch.cull == graphics::CullMode::None ? twoSided : oneSided) += batch.count;
    }

    CHECK(twoSided == 1 && oneSided == 2);
    for (const render::InstanceBatch& batch : bench.renderer.Views()[0].baseBatches) {
        CHECK(batch.cull != graphics::CullMode::None && !batch.selfShadowOnly);
    }
}

// 뒷면을 그리는 인스턴스는 그림자와 화면의 모든 묶음에서 컬하지 않고, 다른 인스턴스는 그대로다.
TEST(ObjectShadow_BackFacesAreDrawnEverywhere) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    bench.firstDrawsBackFaces = true;
    REQUIRE(bench.Start({0, 0, 0}));
    const auto check = [](Span<const render::InstanceBatch> batches) {
        uint32 bothSides = 0;
        uint32 oneSided = 0;
        for (const render::InstanceBatch& batch : batches) {
            (batch.cull == graphics::CullMode::None ? bothSides : oneSided) += batch.count;
        }

        CHECK(bothSides > 0 && oneSided == bothSides * 2);
    };
    const render::ShadowFrame& shadows = bench.renderer.Shadows();
    REQUIRE(shadows.views.Size() == 4u + 1u);
    const render::ShadowViewBatches& range = shadows.ranges[4];
    check(shadows.batches.View().Slice(range.depthOffset, range.depthCount));
    check(bench.renderer.Views()[0].baseBatches.View());
}

// capture view는 하나씩 자기 묶음과 atlas를 갖고 화면 view의 그림자 배치를 바꾸지 않는다.
TEST(ObjectShadow_CaptureViewsHaveTheirOwnAtlas) {
    ShadowBench plain;
    ShadowBench captured;
    REQUIRE(plain.surface.ready && captured.surface.ready);
    REQUIRE(plain.Start({0, 0, 0}));
    render::SceneChangeList changes;
    changes.skyLightChanged = true;
    changes.skyLight.present = true;
    changes.skyLight.source = render::RenderSkyLightSource::CapturedScene;
    changes.skyLight.cubemapResolution = 32;
    // capture는 이 거리부터 그린다. 기본값은 그림자 거리보다 멀어 cascade가 없다.
    changes.skyLight.skyDistanceThreshold = 100.0;
    REQUIRE(captured.Start({0, 0, 0}, changes));
    constexpr uint32 Faces = render::ReflectionCaptureFaceCount;
    REQUIRE(captured.renderer.Views().Size() == 1 + Faces);
    const render::ShadowFrame& expected = plain.renderer.Shadows();
    const render::ShadowFrame& shadows = captured.renderer.Shadows();
    REQUIRE(shadows.groups.Size() == 1 + Faces);
    const Span<const ShadowViewSetup> screen = shadows.GroupViews(0);
    REQUIRE(screen.Size() == expected.views.Size());
    CHECK(shadows.atlas.size == expected.atlas.size);
    for (usize index = 0; index < screen.Size(); ++index) {
        CHECK(screen[index].atlasX == expected.views[index].atlasX &&
              screen[index].atlasY == expected.views[index].atlasY &&
              screen[index].innerResolution == expected.views[index].innerResolution);
    }

    for (uint32 face = 0; face < Faces; ++face) {
        const uint32 group = 1 + face;
        CHECK(captured.renderer.Views()[group].shadowGroup == group);
        CHECK(shadows.groups[group].firstView == group && shadows.groups[group].viewCount == 1);
        const Span<const ShadowViewSetup> own = shadows.GroupViews(group);
        REQUIRE(own.Size() >= 4);
        for (const ShadowViewSetup& setup : own) {
            CHECK(setup.group == group && setup.contextView == group);
            CHECK(setup.kind != ShadowViewKind::Cascade || setup.viewIndex == group);
        }

        CHECK(captured.SunCell(group, 6).y == 4.0f);
    }

    CHECK(shadows.GroupViews(1 + Faces).IsEmpty());
}

// 그림자 view의 View 상수는 카메라 위치·view 원점을 두고 회전·화면 사각형·표본 값만 바꾼다.
TEST(ObjectShadow_ShadowViewConstants) {
    ShadowBench bench;
    REQUIRE(bench.surface.ready);
    REQUIRE(bench.Start({0, 0, 0}));
    const render::RenderViewResult& view = bench.renderer.Views()[0];
    ShadowViewSetup setup = bench.renderer.Shadows().views[0];
    setup.atlasX = 128;
    setup.atlasY = 256;
    setup.tileResolution = 512;
    render::ViewConstants scene = view.constants;
    scene.msaaSampleCount = 4;
    scene.materialTextureMipBias = -1.0f;
    render::ViewConstants out;
    render::MakeShadowViewConstants(setup, view.view, scene, out);
    CHECK(out.renderSize.x == 512.0f && out.invRenderSize.y == 1.0f / 512.0f);
    CHECK(out.viewRectMin.x == 128.0f && out.viewRectMin.y == 256.0f);
    CHECK(out.msaaSampleCount == 1 && out.materialTextureMipBias == 0.0f);
    const shader::ShaderFloat4x4 axes = out.translatedWorldToView;
    const shader::ShaderFloat4x4 expected = render::ToShaderMatrix(
        Mat4d::FromColumns(Vector4<double>(setup.axisX.x, setup.axisX.y, setup.axisX.z, 0.0),
                           Vector4<double>(setup.axisY.x, setup.axisY.y, setup.axisY.z, 0.0),
                           Vector4<double>(setup.axisZ.x, setup.axisZ.y, setup.axisZ.z, 0.0),
                           Vector4<double>(0.0, 0.0, 0.0, 1.0)));
    CHECK(memcmp(&axes, &expected, sizeof(axes)) == 0);
    CHECK(memcmp(&out.cameraPositionHigh, &scene.cameraPositionHigh,
                 sizeof(scene.cameraPositionHigh)) == 0);
    CHECK(memcmp(&out.translatedWorldToCameraView, &scene.translatedWorldToCameraView,
                 sizeof(scene.translatedWorldToCameraView)) == 0);

    // 가상 그림자의 풀에서는 맵마다 다른 값(축과 화면)만 셰이더가 정한다. 그 값을 옮겨 적으면
    // 나머지는 atlas의 것과 같아야 한다(Docs/Design/VirtualShadows 5.6절).
    render::ViewConstants pool;
    render::MakeVirtualShadowViewConstants(view.view, scene, pool);
    CHECK(pool.msaaSampleCount == 1 && pool.materialTextureMipBias == 0.0f);
    pool.translatedWorldToView = out.translatedWorldToView;
    pool.viewToTranslatedWorld = out.viewToTranslatedWorld;
    pool.renderSize = out.renderSize;
    pool.invRenderSize = out.invRenderSize;
    pool.viewRectMin = out.viewRectMin;
    CHECK(memcmp(&pool, &out, sizeof(pool)) == 0);
}

} // namespace object_shadow_tests_file
