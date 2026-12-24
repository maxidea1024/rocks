#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteCullCounters.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolytePageStreaming.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/Test.h>

#include "PolyteStreamingTestData.h"

// Polyte culling의 view 행, 카운터, CPU 기준의 시험이다(Docs/Design/Polyte 5.2–5.4절과 7.2절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_streaming_test;

namespace polyte_cull_tests_file {
namespace {

constexpr float CullNearPlane = 10.0f;
constexpr IntVec2 CullViewSize{1280, 720};

// 원점에서 +X를 보는, 가로 90도의 무한 원근 투영이다(위는 +Z).
PolyteCullCamera MakeCullCamera(const Vec3& position) {
    const float aspect = static_cast<float>(CullViewSize.x) / static_cast<float>(CullViewSize.y);
    PolyteCullCamera camera;
    camera.translatedToClip[0][3] = 1.0f;
    camera.translatedToClip[1][0] = 1.0f;
    camera.translatedToClip[2][1] = aspect;
    camera.translatedToClip[3][2] = CullNearPlane;
    camera.viewToClip[0][0] = 1.0f;
    camera.viewToClip[1][1] = aspect;
    camera.viewToClip[2][3] = 1.0f;
    camera.viewToClip[3][2] = CullNearPlane;
    camera.positionLow = shader::ShaderFloat3{position.x, position.y, position.z};
    camera.viewSize = CullViewSize;
    camera.hzbSize = IntVec2{CullViewSize.x / 2, CullViewSize.y / 2};
    camera.hzbMips = 10;
    return camera;
}

PolyteCullView MakeCullView(const Vec3& position) {
    PolyteCullView view;
    view.current = MakeCullCamera(position);
    view.previous = view.current;
    view.forward = shader::ShaderFloat3{1.0f, 0.0f, 0.0f};
    view.nearPlane = CullNearPlane;
    return view;
}

PolyteCullView MakeCullOrthoView() {
    PolyteCullView view = MakeCullView(Vec3(0.0f, 0.0f, 0.0f));
    for (PolyteCullCamera* camera : {&view.current, &view.previous}) {
        camera->viewToClip = shader::ShaderFloat4x4{};
        camera->viewToClip[1][1] = 0.01f;
        camera->viewToClip[3][3] = 1.0f;
    }

    return view;
}

// 늘리고 돌린 인스턴스 하나의 GPU Scene 항목이다. 축마다의 배율은 scale이고 메시 행은 0이다.
void AppendCullInstance(Array<shader::ShaderFloat4>& scene, const Vec3& position,
                        const Vec3& scale) {
    const usize first = scene.Size();
    REQUIRE(scene.TryResize(first + GpuSceneInstanceFloat4Count));
    shader::ShaderFloat4* const entry = &scene[first];
    // Z 둘레로 돌린다.
    constexpr float Cosine = 0.8f;
    constexpr float Sine = 0.6f;
    entry[GpuSceneCurrentMatrixFloat4] =
        shader::ShaderFloat4{Cosine * scale.x, -Sine * scale.y, 0.0f, position.x};
    entry[GpuSceneCurrentMatrixFloat4 + 1] =
        shader::ShaderFloat4{Sine * scale.x, Cosine * scale.y, 0.0f, position.y};
    entry[GpuSceneCurrentMatrixFloat4 + 2] = shader::ShaderFloat4{0.0f, 0.0f, scale.z, position.z};
    entry[GpuSceneBoundsExtentFloat4] = shader::ShaderFloat4{101.0f, 101.0f, 101.0f, 0.0f};
    entry[GpuSceneWorldOffsetFloat4] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 0.0f};
}

// 스트리밍한 구 하나와 그 GPU 사본이다.
struct CullScene {
    explicit CullScene(Allocator& allocator)
        : mesh(allocator), source(allocator, mesh), streaming(allocator), gpu(allocator),
          scene(allocator) {
        polyte_test::TestMesh sphere(allocator);
        polyte_test::MakeSphere(sphere, 160, 320, 2);
        mesh.Build(sphere, 2);
        streaming.SetCapacity(4096, 4096);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        Step();
    }

    void Step() {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    }

    void Finish() {
        while (streaming.Stats().rootPages + streaming.Stats().streamingPages < mesh.PageCount()) {
            source.CompleteAll();
            Step();
        }
    }

    PolyteCullReferenceInputs Inputs(const PolyteCullView& view) const {
        PolyteCullReferenceInputs inputs;
        inputs.tables.pages = gpu.pages.View();
        inputs.tables.hierarchy = gpu.hierarchy.View();
        inputs.tables.meshes = gpu.rows.View();
        inputs.tables.leaves = gpu.leaves.View();
        inputs.scene = scene.View();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        inputs.views = Span<const PolyteCullView>(&view, 1);
        return inputs;
    }

    StreamedMesh mesh;
    PageSource source;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<shader::ShaderFloat4> scene;
    PolyteCullCandidate candidate;
};

// 고른 cluster들이 메시를 빈틈없이 덮는지 보고 그 수를 준다.
usize CheckCullCovers(const CullScene& scene, const PolyteCullView& view) {
    Allocator& allocator = scene.scene.GetAllocator();
    Array<PolyteCullChoice> choices(allocator);
    CHECK(SelectPolyteClusters(scene.Inputs(view), choices));
    Array<Vec3> corners(allocator);
    for (const PolyteCullChoice& choice : choices) {
        CHECK(choice.chosen == PolyteCullAnswer::Yes);
        CHECK(choice.hardware != PolyteCullAnswer::Maybe);
        AppendClusterCorners(scene.gpu, choice.cluster, scene.mesh.sections, corners);
    }

    CHECK(!choices.IsEmpty());
    CHECK(CountOpenEdges(corners) == 0);
    return choices.Size();
}

} // namespace
} // namespace polyte_cull_tests_file

using namespace polyte_cull_tests_file;

TEST(PolyteCullView_EncodesTheRows) {
    PolyteCullView view = MakeCullView(Vec3(1.0f, 2.0f, 3.0f));
    view.current.positionHigh = shader::ShaderFloat3{4096.0f, 0.0f, -8192.0f};
    view.previous.positionLow = shader::ShaderFloat3{7.0f, 8.0f, 9.0f};
    view.previous.translatedToClip[3][0] = 0.25f;
    view.previous.hzbMips = 9;
    view.occlusion = true;
    PolyteSettings settings;
    settings.maxPixelsPerEdge = 2.0f;
    settings.minPixelsPerEdgeHardware = 16.0f;
    shader::ShaderFloat4 rows[PolyteCullViewRows];
    EncodePolyteCullView(view, settings, rows);

    const float pixels = 0.5f * view.current.viewToClip[1][1] * 720.0f;
    CHECK(rows[polyte_layout::PolyteViewClip].w == 1.0f);
    CHECK(rows[polyte_layout::PolyteViewClip + 1].x == 1.0f);
    CHECK(rows[polyte_layout::PolyteViewClip + 3].z == CullNearPlane);
    CHECK(rows[polyte_layout::PolyteViewPreviousClip + 3].x == 0.25f);
    CHECK(rows[polyte_layout::PolyteViewCameraHigh].x == 4096.0f);
    CHECK(rows[polyte_layout::PolyteViewCameraHigh].z == -8192.0f);
    CHECK(rows[polyte_layout::PolyteViewCameraHigh].w == CullNearPlane);
    CHECK(rows[polyte_layout::PolyteViewCameraLow].y == 2.0f);
    CHECK(rows[polyte_layout::PolyteViewCameraLow].w == pixels / 2.0f);
    CHECK(rows[polyte_layout::PolyteViewPreviousCameraHigh].w == pixels / 16.0f);
    CHECK(rows[polyte_layout::PolyteViewPreviousCameraLow].z == 9.0f);
    CHECK(rows[polyte_layout::PolyteViewForward].x == 1.0f);
    CHECK(rows[polyte_layout::PolyteViewForward].w ==
          static_cast<float>(polyte_layout::PolyteViewOcclusion));
    CHECK(rows[polyte_layout::PolyteViewSizes].y == 720.0f);
    CHECK(rows[polyte_layout::PolyteViewSizes].z == 640.0f);
    CHECK(rows[polyte_layout::PolyteViewProjection].y == CullNearPlane);
    CHECK(rows[polyte_layout::PolyteViewMips].x == 10.0f);
    CHECK(rows[polyte_layout::PolyteViewMips].y == 9.0f);
}

TEST(PolyteCullView_FlagsFollowTheProjection) {
    const auto flags = [](const PolyteCullView& view) {
        shader::ShaderFloat4 rows[PolyteCullViewRows];
        EncodePolyteCullView(view, PolyteSettings{}, rows);
        return static_cast<uint32>(rows[polyte_layout::PolyteViewForward].w);
    };
    // 원근은 늘 가까운 평면으로 자른다.
    PolyteCullView view = MakeCullView(Vec3(0.0f, 0.0f, 0.0f));
    view.nearClip = false;
    CHECK(flags(view) == 0);
    PolyteCullView ortho = MakeCullOrthoView();
    CHECK(flags(ortho) == polyte_layout::PolyteViewOrtho);
    ortho.nearClip = false;
    ortho.occlusion = true;
    CHECK(flags(ortho) == (polyte_layout::PolyteViewOrtho | polyte_layout::PolyteViewNoNearClip |
                           polyte_layout::PolyteViewOcclusion));

    // 투영 방식이 바뀌었거나 이전 HZB가 없으면 가림을 보지 않는다.
    view.occlusion = true;
    view.previous = ortho.previous;
    CHECK(flags(view) == 0);
    view.previous = view.current;
    CHECK(flags(view) == polyte_layout::PolyteViewOcclusion);
    view.previous.hzbMips = 0;
    CHECK(flags(view) == 0);
}

TEST(PolyteCullCounters_DecodesThePlaces) {
    uint8 bytes[PolyteCullCountersBytes] = {};
    for (uint32 word = 0; word < PolyteCullCountersWidth; ++word) {
        StoreLittleEndian<uint32>(bytes + word * sizeof(uint32), 0x01000000u + word);
    }

    const PolyteCullCounters counters = DecodePolyteCullCounters(bytes);
    CHECK(counters.nodes == 0x01000000u + polyte_layout::PolyteStateNodes);
    CHECK(counters.clusters == 0x01000000u + polyte_layout::PolyteStateClusters);
    CHECK(counters.visible == 0x01000000u + polyte_layout::PolyteStateVisible);
    CHECK(counters.softwareClusters == 0x01000000u + polyte_layout::PolyteStateSoftware);
    CHECK(counters.hardwareClusters == 0x01000000u + polyte_layout::PolyteStateHardware);
    CHECK(counters.instances == 0x01000000u + polyte_layout::PolyteStateInstances);
    CHECK(counters.postInstances == 0x01000000u + polyte_layout::PolyteStatePostInstances);
}

TEST(PolyteCullCounters_GrowsUntilTheListsFit) {
    PolyteSettings settings;
    settings.maxNodes = 1000;
    settings.maxCandidateClusters = 4096;
    settings.maxVisibleClusters = 4096;
    PolyteCullCapacity capacity{100, 100, 100};
    PolyteCullCounters counters;
    counters.nodes = 100;
    counters.clusters = 101;
    counters.visible = 1601;
    PolyteCullGrowth grown = GrowPolyteCullCapacity(capacity, counters, settings);
    CHECK(!grown.overflow);
    CHECK(grown.capacity.nodes == 100 && grown.capacity.clusters == 200 &&
          grown.capacity.visible == 3200);

    // 상한에서 멈추고 넘침을 알린다.
    counters.nodes = 1001;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(grown.overflow && grown.capacity.nodes == 1000);
    counters.nodes = NumericLimits<uint32>::Max();
    settings.maxNodes = NumericLimits<uint32>::Max();
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && grown.capacity.nodes == NumericLimits<uint32>::Max());

    // 낮춘 상한은 줄인 용량으로 돌아온다.
    counters.nodes = 10;
    settings.maxNodes = 64;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && grown.capacity.nodes == 64);
}

TEST(PolyteCullReference_CoversTheMeshAtEveryDistance) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.5f, 0.75f));
    constexpr float Distances[] = {400.0f, 1000.0f, 4000.0f, 20000.0f};
    // 루트 page만 있어도 빈틈이 없다.
    for (const float distance : Distances) {
        CheckCullCovers(scene, MakeCullView(Vec3(-distance, 0.0f, 0.0f)));
    }

    scene.Finish();
    usize previous = NumericLimits<usize>::Max();
    for (const float distance : Distances) {
        const usize count = CheckCullCovers(scene, MakeCullView(Vec3(-distance, 0.0f, 0.0f)));
        CHECK(count <= previous);
        previous = count;
    }

    CHECK(previous < 8);
}

TEST(PolyteCullReference_CullsTheScreenAndTheOccluder) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    scene.Finish();
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    const PolyteCullView front = MakeCullView(Vec3(-500.0f, 0.0f, 0.0f));
    const auto count = [&](const PolyteCullView& view, float occluder) {
        PolyteCullReferenceInputs inputs = scene.Inputs(view);
        inputs.occluderDepth = occluder;
        Array<PolyteCullChoice> choices(allocator);
        CHECK(SelectPolyteClusters(inputs, choices));
        return choices.Size();
    };
    const usize all = count(front, 0.0f);
    // 구는 400–600 cm에 있다.
    CHECK(count(front, CullNearPlane / 700.0f) == all);
    const usize half = count(front, CullNearPlane / 500.0f);
    CHECK(half > 0 && half < all);
    CHECK(count(front, CullNearPlane / 300.0f) == 0);

    // 뒤와 옆은 버리고, 가장자리에 걸치면 일부만 고른다.
    CHECK(count(MakeCullView(Vec3(500.0f, 0.0f, 0.0f)), 0.0f) == 0);
    CHECK(count(MakeCullView(Vec3(-500.0f, 800.0f, 0.0f)), 0.0f) == 0);
    const PolyteCullView side = MakeCullView(Vec3(-500.0f, 500.0f, 0.0f));
    const usize edge = count(side, 0.0f);

    // 늘 보임 플래그는 화면과 가림을 보지 않는다.
    scene.candidate.row |= polyte_layout::PolyteAlwaysVisible;
    CHECK(count(front, 1.0f) == all);
    CHECK(edge > 0 && edge < count(side, 0.0f));
    scene.candidate.row = 0;

    // 메시 행이 없는 인스턴스는 고르지 않는다.
    scene.scene[GpuSceneWorldOffsetFloat4].z = 0.0f;
    CHECK(count(front, 0.0f) == 0);
    scene.scene[GpuSceneWorldOffsetFloat4].z = 2.0f;
    Array<PolyteCullChoice> choices(allocator);
    CHECK(SelectPolyteClusters(scene.Inputs(front), choices).Error() == ErrorCode::CorruptData);
}

TEST(PolyteCullReference_ChoosesHardwareForLargeTriangles) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    scene.Finish();
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    const auto hardware = [&](float distance, usize& total) {
        const PolyteCullView view = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        Array<PolyteCullChoice> choices(allocator);
        CHECK(SelectPolyteClusters(scene.Inputs(view), choices));
        usize result = 0;
        for (const PolyteCullChoice& choice : choices) {
            result += choice.hardware == PolyteCullAnswer::Yes ? 1 : 0;
        }

        total = choices.Size();
        return result;
    };
    usize total = 0;
    // 구의 모서리는 2 cm 남짓이다: 붙어서 보면 32 픽셀을 넘고, 멀면 한 픽셀 남짓이다.
    CHECK(hardware(103.0f, total) > 0 && total > 0);
    CHECK(hardware(2000.0f, total) == 0 && total > 0);
}
