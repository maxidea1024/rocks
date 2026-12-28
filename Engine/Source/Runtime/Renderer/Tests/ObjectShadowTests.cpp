#include "RendererTestMaterials.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/ShadowViewConstants.h>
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
    ShadowBench() noexcept
        : scheduler(allocator), renderer(allocator, {&scheduler, render::DefaultFrameSlots}),
          surface(allocator, {}) {
        renderer.SetMaterialContext(&context.context);
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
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
        const render::RenderMaterialAdd materialAdds[] = {{Surface, surface.Desc()}};
        const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        render::RenderInstanceAdd adds[3];
        for (uint32 index = 0; index < 3; ++index) {
            render::RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld = Mat4d::Translation(Vec3d(1000.0, index * 300.0 - 300.0, 0.0));
            desc.sectionMaterials = Span<const RenderMaterialId>(&Surface, 1);
            desc.flags |= render::RenderInstanceCastShadow | extraFlags[index];
            desc.drawBackFaces = index == 0 && firstDrawsBackFaces;
            adds[index] = {Instance(index), desc};
        }

        const render::RenderLightAdd lights[] = {{render::RenderLightId{SlotHandle{0, 1}}, Sun()},
                                                 {render::RenderLightId{SlotHandle{1, 1}}, Spot()}};
        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        changes.lightAdds = lights;
        return Frame(changes);
    }

    bool Frame(const render::SceneChangeList& changes) noexcept {
        render::RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // 그림자 view 하나가 그리는 인스턴스 수다.
    uint32 CasterCount(usize shadow) const noexcept {
        const render::ShadowFrame& frame = renderer.Shadows();
        const render::ShadowViewBatches& range = frame.ranges[shadow];
        return InstanceTotal(frame.batches.View().Slice(range.depthOffset, range.depthCount)) +
               InstanceTotal(frame.batches.View().Slice(range.materialOffset, range.materialCount));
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
};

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

    // local은 −d다.
    settings.quality = 1;
    ShadowViewSetup spot = render::MakeSpotShadow(Spot(), 0, 248, 1.0f, settings);
    spot.placed = true;
    render::PackShadowViewData(spot, Spot(), settings, Vec3d(0.0, 0.0, 0.0), 1024, data);
    CHECK(data[6].x == -3.0f);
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
}

} // namespace object_shadow_tests_file
