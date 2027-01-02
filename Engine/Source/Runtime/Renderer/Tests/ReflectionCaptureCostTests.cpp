#include "../../RenderBase/Tests/CapturedLogs.h"
#include "PolyteSceneBench.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/ReflectionCaptureCost.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 반사 캡처와 하늘빛 캡처의 면을 Polyte로 그리는지, 보통 메시로 너무 많이 그리면 알리는지를 본다
// (Docs/Design/Renderer 30.3절 "캡처가 쓰는 렌더 경로").
using namespace rocks;
using namespace rocks::render;

namespace reflection_capture_cost_tests_file {

using polyte_scene_test::BuildPolyteSphere;
using polyte_streaming_test::PageSource;
using polyte_streaming_test::StreamedMesh;
using renderer_test::BoxMesh;
using renderer_test::BoxMeshId;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceAddOf;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;
using renderer_test::TranslationOf;
using testing::CapturedLogs;

constexpr RenderSceneId Scene{18, 1, 0};
constexpr uint32 FrameSlots = 2;
constexpr RenderMaterialId SkyId{SlotHandle{1, 1}};
// Polyte가 있는 메시, 없는 메시, Polyte가 없고 삼각형이 아주 많은 메시의 번호다.
constexpr uint32 PolyteMesh = 0;
constexpr uint32 PlainMesh = 1;
constexpr uint32 HugeMesh = 2;
constexpr uint32 BoxTriangles = 12;
constexpr uint32 HugeTriangles = 400'000'000;
constexpr uint32 SkyResolution = 32;
constexpr char TooManyTriangles[] =
    "Captures draw up to {Count} million triangles of ordinary meshes this frame ({Views} faces, "
    "limit {Limit} million); the GPU may take seconds or be reset. Use Polyte, simpler fallback "
    "meshes or a shorter draw distance (reported once)";

ViewDesc ViewOf(uint32 index, RenderPath path) noexcept {
    ViewDesc view;
    view.id = ViewId{SlotHandle{index, 1}};
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = view.renderSize;
    view.outputSize = view.renderSize;
    view.renderPath = path;
    return view;
}

TestMaterialOptions SkyOptions() noexcept {
    TestMaterialOptions options;
    options.isSky = true;
    options.shaderSet = 0x61;
    return options;
}

// 물체는 모두 캡처 자리를 감싸므로 여섯 면에 모두 보인다.
struct CaptureBench {
    explicit CaptureBench(bool polyteSupported = true) noexcept
        : scheduler(allocator), polyte(allocator), source(allocator, polyte),
          laterSources{PageSource(allocator, polyte), PageSource(allocator, polyte)},
          withPolyte(50.0), plain(50.0), huge(50.0), opaque(allocator, {}),
          sky(allocator, SkyOptions()), renderer(allocator, MakeDesc(scheduler)) {
        BuildPolyteSphere(polyte);
        renderer.SetMaterialContext(&context.context);
        PolyteCaps caps;
        caps.supported = polyteSupported;
        caps.maxBufferBytes = 64ull * 1024ull * 1024ull;
        renderer.SetPolyteCaps(caps);
        desc = polyte.Desc(&source);
        withPolyte.desc.polyte = &desc;
        huge.section.indexCount = HugeTriangles * 3;
        ready = opaque.ready && sky.ready;
    }

    // 렌더러의 소멸자는 진행 읽기의 complete를 기다린다.
    ~CaptureBench() {
        source.CompleteAll();
        for (PageSource& later : laterSources) {
            later.CompleteAll();
        }
    }

    static RendererDesc MakeDesc(WorkerScheduler& workers) noexcept {
        RendererDesc result{&workers, FrameSlots};
        result.reflectionCapturesPerFrame = 0;
        return result;
    }

    // 메시와 머티리얼을 넣고 mesh번 메시의 물체 하나를 놓는다.
    bool Start(uint32 mesh, Span<const ViewDesc> views) noexcept {
        const RenderMeshAdd meshes[] = {{BoxMeshId(PolyteMesh), withPolyte.desc},
                                        {BoxMeshId(PlainMesh), plain.desc},
                                        {BoxMeshId(HugeMesh), huge.desc}};
        const RenderMaterialAdd materials[] = {{DrawMaterialId, opaque.Desc()},
                                               {SkyId, sky.Desc()}};
        const RenderInstanceAdd instances[] = {
            InstanceAddOf(0, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(mesh))};
        SceneChangeList changes;
        changes.meshAdds = meshes;
        changes.materialAdds = materials;
        changes.adds = instances;
        return Frame(views, changes) && Frame(views);
    }

    bool Frame(Span<const ViewDesc> views, const SceneChangeList& changes = {}) noexcept {
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = views;
        packet.changes = changes;
        return renderer.ApplyFrame(packet, renderer.FrameNumber() + 1).IsOk();
    }

    // 반사 캡처 하나를 새로 놓고 찍는다.
    bool Capture(uint32 index, Span<const ViewDesc> views) noexcept {
        RenderReflectionCaptureDesc capture;
        capture.shape = RenderReflectionCaptureShape::Sphere;
        capture.influenceRadius = 100.0;
        const RenderReflectionCaptureAdd adds[] = {
            {RenderReflectionCaptureId{SlotHandle{index, 1}}, capture}};
        SceneChangeList changes;
        changes.reflectionCaptureAdds = adds;
        return Frame(views, changes);
    }

    // 이 프레임의 면이 여섯이고, 모두 path로 그리고, 물체를 usesPolyte가 말하는 한 가지로만
    // 그리는가다.
    bool FacesDraw(RenderPath path, bool usesPolyte) const noexcept {
        uint32 faces = 0;
        bool same = true;
        for (const RenderViewResult& view : renderer.Views()) {
            if (!view.reflectionCapture) {
                continue;
            }

            ++faces;
            same = same && view.view.renderPath == path && !view.view.subsurfaceScattering;
            same = same && view.polyte.candidates.Size() == (usesPolyte ? 1u : 0u);
            same = same && view.baseBatches.IsEmpty() == usesPolyte;
        }

        return same && faces == ReflectionCaptureFaceCount;
    }

    uint64 Triangles() const noexcept {
        return renderer.ReflectionCaptures().meshTriangles;
    }

    SystemAllocator allocator;
    WorkerScheduler scheduler;
    renderer_test::TestMaterialContext context;
    StreamedMesh polyte;
    PageSource source;
    // 나중에 넣는 Polyte 메시의 것이다. 렌더러보다 오래 산다.
    PageSource laterSources[2];
    BoxMesh withPolyte;
    BoxMesh plain;
    BoxMesh huge;
    TestMaterial opaque;
    TestMaterial sky;
    RenderMeshPolyteDesc desc;
    Renderer renderer;
    bool ready = false;
};

// 화면 가운데 하나라도 Polyte를 그리면 캡처도 Polyte로 그린다. 화면이 모두 Forward+면 캡처도 화면과
// 같은 대체 메시를 그린다.
TEST(ReflectionCapture_DrawsPolyteLikeTheScreens) {
    const ViewDesc forward = ViewOf(0, RenderPath::ForwardPlus);
    const ViewDesc deferred = ViewOf(0, RenderPath::Deferred);
    const ViewDesc mixed[] = {ViewOf(0, RenderPath::ForwardPlus), ViewOf(1, RenderPath::Deferred)};
    const struct {
        Span<const ViewDesc> views;
        bool usesPolyte;
    } cases[] = {{Span<const ViewDesc>(&forward, 1), false},
                 {Span<const ViewDesc>(&deferred, 1), true},
                 {mixed, true},
                 {Span<const ViewDesc>(), true}};
    for (const auto& value : cases) {
        CaptureBench bench;
        REQUIRE(bench.ready && bench.Start(PolyteMesh, value.views));
        REQUIRE(bench.renderer.Polyte().IsActive());
        REQUIRE(bench.Capture(0, value.views));
        CHECK(bench.FacesDraw(value.usesPolyte ? RenderPath::Deferred : RenderPath::ForwardPlus,
                              value.usesPolyte));
        CHECK(bench.Triangles() ==
              (value.usesPolyte ? 0u : uint64{BoxTriangles} * ReflectionCaptureFaceCount));
        // 찍지 않는 프레임은 센 것이 없다.
        REQUIRE(bench.Frame(value.views));
        CHECK(bench.Triangles() == 0);
    }
}

// Polyte를 끄거나 장치가 그리지 못하면 화면이 Deferred여도 캡처는 Forward+다. Polyte가 없는 메시는
// Deferred 캡처에서도 보통 메시로 그리고 그 삼각형을 센다.
TEST(ReflectionCapture_WithoutPolyteStaysForward) {
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    constexpr uint64 Expected = uint64{BoxTriangles} * ReflectionCaptureFaceCount;
    {
        CaptureBench bench;
        REQUIRE(bench.ready && bench.Start(PolyteMesh, views));
        PolyteSettings settings;
        settings.enabled = false;
        bench.renderer.Polyte().SetSettings(settings);
        REQUIRE(bench.Capture(0, views));
        CHECK(bench.FacesDraw(RenderPath::ForwardPlus, false) && bench.Triangles() == Expected);
    }

    {
        CaptureBench bench(false);
        REQUIRE(bench.ready && bench.Start(PolyteMesh, views));
        REQUIRE(bench.Capture(0, views));
        CHECK(bench.FacesDraw(RenderPath::ForwardPlus, false) && bench.Triangles() == Expected);
    }

    CaptureBench bench;
    REQUIRE(bench.ready && bench.Start(PlainMesh, views));
    REQUIRE(bench.Capture(0, views));
    CHECK(bench.FacesDraw(RenderPath::Deferred, false) && bench.Triangles() == Expected);
}

// 장면을 찍는 sky light도 Polyte로 그린다. 하늘 메시만 찍는 실시간 sky light는 Forward+ 그대로다.
TEST(ReflectionCapture_SkyLightCaptureDrawsPolyte) {
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    CaptureBench bench;
    REQUIRE(bench.ready && bench.Start(PolyteMesh, views));
    SceneChangeList changes;
    changes.skyLightChanged = true;
    changes.skyLight.present = true;
    changes.skyLight.source = RenderSkyLightSource::CapturedScene;
    changes.skyLight.realTimeCapture = false;
    changes.skyLight.cubemapResolution = SkyResolution;
    // 이 거리가 면의 근평면이라 물체(한 변 100 cm)보다 작게 둔다.
    changes.skyLight.skyDistanceThreshold = 1.0;
    REQUIRE(bench.Frame(views, changes));
    REQUIRE(bench.renderer.SkyLight().captureViews && !bench.renderer.SkyLight().skyMeshes);
    CHECK(bench.FacesDraw(RenderPath::Deferred, true) && bench.Triangles() == 0);

    RenderInstanceAdd dome =
        InstanceAddOf(1, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(PlainMesh));
    dome.desc.sectionMaterials = Span<const RenderMaterialId>(&SkyId, 1);
    const RenderInstanceAdd domes[] = {dome};
    changes.adds = domes;
    changes.skyLight.realTimeCapture = true;
    REQUIRE(bench.Frame(views, changes));
    REQUIRE(bench.renderer.SkyLight().captureViews && bench.renderer.SkyLight().skyMeshes);
    uint32 faces = 0;
    for (const RenderViewResult& face : bench.renderer.Views()) {
        if (face.skyLightCapture) {
            ++faces;
            CHECK(face.view.renderPath == RenderPath::ForwardPlus);
            CHECK(!face.skyBatches.IsEmpty() && face.polyte.candidates.IsEmpty());
        }
    }

    CHECK(faces == ReflectionCaptureFaceCount);
}

// 루트 page가 올라오지 않은 Polyte 메시가 있으면 찍지 않는다. 그 전에 찍으면 줄이지 않은 대체
// 메시를 그린다. 갱신마다 메시 하나만 올리게 해서 둘째 메시가 한 프레임을 기다리게 한다.
TEST(ReflectionCapture_WaitsForPolyteRoots) {
    constexpr uint32 FirstMesh = 3;
    constexpr uint32 SecondMesh = 4;
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    constexpr bool SkyLights[] = {false, true};
    for (const bool skyLight : SkyLights) {
        CaptureBench bench;
        PolytePageStreaming& streaming = bench.renderer.Polyte().Streaming();
        streaming.SetUploadLimit(0);
        REQUIRE(bench.ready && bench.Start(PolyteMesh, views));
        REQUIRE(streaming.WaitingRootMeshes() == 0);
        streaming.MarkUploaded();

        const RenderMeshPolyteDesc polytes[] = {bench.polyte.Desc(&bench.laterSources[0]),
                                                bench.polyte.Desc(&bench.laterSources[1])};
        BoxMesh first(50.0);
        BoxMesh second(50.0);
        first.desc.polyte = &polytes[0];
        second.desc.polyte = &polytes[1];
        const RenderMeshAdd meshes[] = {{BoxMeshId(FirstMesh), first.desc},
                                        {BoxMeshId(SecondMesh), second.desc}};
        const RenderInstanceId removed[] = {InstanceId(0)};
        const RenderInstanceAdd instances[] = {
            InstanceAddOf(1, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(SecondMesh))};
        RenderReflectionCaptureDesc capture;
        capture.shape = RenderReflectionCaptureShape::Sphere;
        capture.influenceRadius = 100.0;
        const RenderReflectionCaptureAdd captures[] = {
            {RenderReflectionCaptureId{SlotHandle{0, 1}}, capture}};
        SceneChangeList changes;
        changes.meshAdds = meshes;
        changes.removes = removed;
        changes.adds = instances;
        if (skyLight) {
            changes.skyLightChanged = true;
            changes.skyLight.present = true;
            changes.skyLight.source = RenderSkyLightSource::CapturedScene;
            changes.skyLight.realTimeCapture = false;
            changes.skyLight.cubemapResolution = SkyResolution;
            changes.skyLight.skyDistanceThreshold = 1.0;
        } else {
            changes.reflectionCaptureAdds = captures;
        }

        REQUIRE(bench.Frame(views, changes));
        CHECK(streaming.WaitingRootMeshes() == 1);
        for (const RenderViewResult& drawn : bench.renderer.Views()) {
            CHECK(!drawn.reflectionCapture);
        }

        streaming.MarkUploaded();
        REQUIRE(bench.Frame(views));
        CHECK(streaming.WaitingRootMeshes() == 0);
        CHECK(bench.FacesDraw(RenderPath::Deferred, true));
    }
}

// 그리기가 실패해 꺼진 Polyte가 되살아나면 capture를 다시 찍는다. 꺼져 있는 동안은 저절로 다시 찍지
// 않는다. 그때 찍으면 줄이지 않은 대체 메시를 그린다.
TEST(ReflectionCapture_TakenAgainWhenPolyteReturns) {
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    CaptureBench bench;
    REQUIRE(bench.ready && bench.Start(PolyteMesh, views));
    REQUIRE(bench.Capture(0, views));
    REQUIRE(bench.FacesDraw(RenderPath::Deferred, true));
    // 꺼진 적이 없으면 다시 찍지 않는다.
    bench.renderer.ReopenPolyte();
    REQUIRE(bench.Frame(views));
    CHECK(bench.renderer.ReflectionCaptures().jobs.IsEmpty());

    bench.renderer.Polyte().MarkUnavailable("test");
    REQUIRE(bench.Frame(views));
    CHECK(!bench.renderer.Polyte().IsActive());
    CHECK(bench.renderer.ReflectionCaptures().jobs.IsEmpty());

    bench.renderer.ReopenPolyte();
    REQUIRE(bench.Frame(views));
    CHECK(bench.renderer.ReflectionCaptures().jobs.Size() == 1);
    CHECK(bench.FacesDraw(RenderPath::Deferred, true));
}

// 보통 메시의 삼각형이 한도를 넘으면 한 번 알리고, 한도 안의 캡처를 찍은 뒤에는 다시 알린다.
TEST(ReflectionCapture_ReportsTooManyTriangles) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    const ViewDesc view = ViewOf(0, RenderPath::Deferred);
    const Span<const ViewDesc> views(&view, 1);
    CaptureBench bench;
    REQUIRE(bench.ready && bench.Start(HugeMesh, views));
    REQUIRE(bench.Capture(0, views));
    constexpr uint64 Expected = uint64{HugeTriangles} * ReflectionCaptureFaceCount;
    static_assert(Expected > ReflectionCaptureTriangleLimit);
    CHECK(bench.Triangles() == Expected);
    CHECK(logs.Count(LogLevel::Warning, TooManyTriangles) == 1);
    // 찍지 않는 프레임이 사이에 있어도 되풀이하지 않는다.
    REQUIRE(bench.Frame(views) && bench.Capture(1, views));
    CHECK(logs.Count(LogLevel::Warning, TooManyTriangles) == 1);

    const RenderInstanceId removed[] = {InstanceId(0)};
    const RenderInstanceAdd small[] = {
        InstanceAddOf(1, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(PlainMesh))};
    SceneChangeList replaced;
    replaced.removes = removed;
    replaced.adds = small;
    REQUIRE(bench.Frame(views, replaced) && bench.Capture(2, views));
    CHECK(bench.Triangles() == uint64{BoxTriangles} * ReflectionCaptureFaceCount);
    CHECK(logs.Count(LogLevel::Warning, TooManyTriangles) == 1);

    const RenderInstanceAdd large[] = {
        InstanceAddOf(2, TranslationOf(0.0), PlainInstanceFlags, BoxMeshId(HugeMesh))};
    SceneChangeList added;
    added.adds = large;
    REQUIRE(bench.Frame(views, added) && bench.Capture(3, views));
    CHECK(logs.Count(LogLevel::Warning, TooManyTriangles) == 2);
}

} // namespace reflection_capture_cost_tests_file
