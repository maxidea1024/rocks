#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PolyteCullCounters.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolytePageStreaming.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/Test.h>

#include "PolyteCullTestScene.h"
#include "PolyteStreamingTestData.h"

// Polyte culling의 view 행, 카운터, CPU 기준의 시험이다(Docs/Design/Polyte 5.2–5.4절과 7.2절).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::polyte_cull_test;
using namespace rocks::polyte_streaming_test;

namespace polyte_cull_tests_file {
namespace {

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

TEST(PolyteCullView_EncodesTheRows) {
    PolyteCullView view = MakeCullView(Vec3(1.0f, 2.0f, 3.0f));
    view.current.positionHigh = shader::ShaderFloat3{4096.0f, 0.0f, -8192.0f};
    view.previous.positionLow = shader::ShaderFloat3{7.0f, 8.0f, 9.0f};
    view.previous.translatedToClip[3][0] = 0.25f;
    view.previous.hzbMips = 9;
    view.occlusion = true;
    view.cullCameraCount = 2;
    view.cullCameras[1] = shader::ShaderFloat4{30.0f, 40.0f, 50.0f, 0.0f};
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
    CHECK(rows[polyte_layout::PolyteViewMips].z == 2.0f);
    CHECK(rows[polyte_layout::PolyteViewCullCameras].x == 0.0f);
    CHECK(rows[polyte_layout::PolyteViewCullCameras + 1].y == 40.0f);
}

// 원근 view와 직교 view 모두 자기 카메라에서 인스턴스의 거리를 잰다.
TEST(PolyteCullView_MeasuresFromItsCamera) {
    ViewConstants constants;
    const shader::ShaderFloat3 forward{1.0f, 0.0f, 0.0f};
    constants.viewToClip = MakeCullView(Vec3(0.0f, 0.0f, 0.0f)).current.viewToClip;
    const PolyteCullView view = MakePolyteCullView(constants, forward, CullViewSize);
    CHECK(view.cullCameraCount == 1 && view.cullCameras[0].x == 0.0f);
    constants.viewToClip = MakeCullOrthoView().current.viewToClip;
    CHECK(MakePolyteCullView(constants, forward, CullViewSize).cullCameraCount == 1);
}

// voxel의 잡음은 temporal AA가 프레임을 섞을 때만 움직인다.
TEST(PolyteCullView_NoiseFollowsTemporalAntiAliasing) {
    ViewConstants constants;
    const shader::ShaderFloat3 forward{1.0f, 0.0f, 0.0f};
    constants.viewToClip = MakeCullView(Vec3(0.0f, 0.0f, 0.0f)).current.viewToClip;
    constants.stateFrameIndex = PolyteNoiseFrames + 7;
    CHECK(MakePolyteCullView(constants, forward, CullViewSize).noiseFrame == 0);
    constants.temporalAaParams = {3.0f, 8.0f, 0.0f, 0.0f};
    const PolyteCullView view = MakePolyteCullView(constants, forward, CullViewSize);
    shader::ShaderFloat4 rows[PolyteCullViewRows];
    EncodePolyteCullView(view, PolyteSettings{}, rows);
    CHECK(rows[polyte_layout::PolyteViewMips].w == 7.0f);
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
    CHECK(counters.materialClusters == 0x01000000u + polyte_layout::PolyteStateMaterialClusters);
    CHECK(counters.patches == 0x01000000u + polyte_layout::PolyteStatePatches);
    CHECK(counters.microTriangles == 0x01000000u + polyte_layout::PolyteStateMicroTriangles);
    CHECK(counters.hardwareVoxels == 0x01000000u + polyte_layout::PolyteStateHardwareVoxels);
    CHECK(counters.voxelClusters == 0x01000000u + polyte_layout::PolyteStateVoxelClusters);
    CHECK(counters.bricks == 0x01000000u + polyte_layout::PolyteStateBricks);
    CHECK(counters.softwareTriangles == 0x01000000u + polyte_layout::PolyteStateSoftwareTriangles);
    CHECK(counters.hardwareTriangles == 0x01000000u + polyte_layout::PolyteStateHardwareTriangles);
    CHECK(counters.hiddenInstances == 0x01000000u + polyte_layout::PolyteStateHiddenInstances);
    CHECK(counters.hiddenNodes == 0x01000000u + polyte_layout::PolyteStateHiddenNodes);
    CHECK(counters.hiddenClusters == 0x01000000u + polyte_layout::PolyteStateHiddenClusters);
    CHECK(counters.dicingLost == 0x01000000u + polyte_layout::PolyteStateDicingLost);
    CHECK(counters.dicedTriangles == 0x01000000u + polyte_layout::PolyteStateDicedTriangles);
    CHECK(counters.hiddenPatches == 0x01000000u + polyte_layout::PolyteStateHiddenPatches);
    CHECK(counters.hiddenMicroTriangles ==
          0x01000000u + polyte_layout::PolyteStateHiddenMicroTriangles);
    CHECK(counters.emptyMicroTriangles ==
          0x01000000u + polyte_layout::PolyteStateEmptyMicroTriangles);
    CHECK(counters.flatMicroTriangles ==
          0x01000000u + polyte_layout::PolyteStateFlatMicroTriangles);
    for (uint32 size = 0; size < polyte_layout::PolytePatchSizeCount; ++size) {
        CHECK(counters.patchSizes[size] ==
              0x01000000u + polyte_layout::PolyteStatePatchSizes + size);
    }

    CHECK(counters.queuedPatches == 0x01000000u + polyte_layout::PolyteStateQueuedPatches);
    CHECK(counters.finishedPatches == 0x01000000u + polyte_layout::PolyteStateFinishedPatches);
    CHECK(counters.immediateTriangles ==
          0x01000000u + polyte_layout::PolyteStateImmediateTriangles);
    CHECK(counters.droppedTriangles == 0x01000000u + polyte_layout::PolyteStateDroppedTriangles);
    CHECK(counters.unfinishedPatches == 0x01000000u + polyte_layout::PolyteStateUnfinishedPatches);
    CHECK(counters.instances == 0x01000000u + polyte_layout::PolyteStateInstances);
    CHECK(counters.postInstances == 0x01000000u + polyte_layout::PolyteStatePostInstances);
}

TEST(PolyteCullCounters_GrowsUntilTheListsFit) {
    PolyteSettings settings;
    settings.maxNodes = 1000;
    settings.maxCandidateClusters = 4096;
    settings.maxVisibleClusters = 4096;
    settings.maxMaterialClusters = 400;
    settings.maxPatches = 4096;
    settings.maxMicroTriangles = 1u << 20;
    PolyteCullCapacity capacity{100, 100, 100, 100, 100, 1000};
    PolyteCullCounters counters;
    counters.nodes = 100;
    counters.clusters = 101;
    counters.visible = 1601;
    counters.materialClusters = 300;
    counters.patches = 201;
    counters.microTriangles = 2000;
    PolyteCullGrowth grown = GrowPolyteCullCapacity(capacity, counters, settings);
    CHECK(!grown.overflow);
    CHECK(grown.capacity.nodes == 100 && grown.capacity.clusters == 200 &&
          grown.capacity.visible == 3200 && grown.capacity.material == 400);
    // 변위의 목록은 센 수와 상관없이 상한이다. 아직 센 프레임이 없어도 같다.
    CHECK(grown.capacity.patches == 4096 && grown.capacity.microTriangles == 1u << 20);
    const PolyteCullGrowth first = GrowPolyteCullCapacity(capacity, PolyteCullCounters{}, settings);
    CHECK(!first.overflow && !first.dicingOverflow && first.capacity.nodes == 100);
    CHECK(first.capacity.patches == 4096 && first.capacity.microTriangles == 1u << 20);

    // 상한에서 멈추고 넘침을 알린다.
    counters.nodes = 1001;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(grown.overflow && grown.capacity.nodes == 1000);
    counters.nodes = NumericLimits<uint32>::Max();
    settings.maxNodes = NumericLimits<uint32>::Max();
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && grown.capacity.nodes == NumericLimits<uint32>::Max());

    // 변위의 목록은 넘쳐도 다시 나눠 들었으면 빠진 표면이 없다(9.4.1절).
    counters.patches = 4097;
    counters.microTriangles = (1u << 20) + 1;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && !grown.dicingOverflow);
    CHECK(grown.capacity.patches == 4096 && grown.capacity.microTriangles == 1u << 20);
    counters.dicingLost = 1;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && grown.dicingOverflow);

    // 낮춘 상한은 줄인 용량으로 돌아온다.
    counters.nodes = 10;
    settings.maxNodes = 64;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    settings.maxPatches = 0;
    grown = GrowPolyteCullCapacity(grown.capacity, counters, settings);
    CHECK(!grown.overflow && grown.capacity.nodes == 64 && grown.capacity.patches == 1);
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

// 묶음의 인스턴스는 거리 카메라 가운데 하나에서라도 그리기 거리 안이어야 한다.
TEST(PolyteCullReference_CullsByTheDrawDistance) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    scene.Finish();
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    scene.scene[GpuSceneBoundsExtentFloat4].w = 2.0f;
    shader::ShaderFloat4 groups[2 * InstanceGroupFloat4Count] = {};
    shader::ShaderFloat4& limits = groups[InstanceGroupFloat4Count + InstanceGroupDistanceFloat4];
    // 카메라에서 500 cm다.
    PolyteCullView view = MakeCullView(Vec3(-500.0f, 0.0f, 0.0f));
    view.cullCameraCount = 1;
    const auto count = [&](float least, float most) {
        limits.z = least * least;
        limits.w = most * most;
        PolyteCullReferenceInputs inputs = scene.Inputs(view);
        inputs.instanceGroups = Span<const shader::ShaderFloat4>(groups);
        Array<PolyteCullChoice> choices(allocator);
        CHECK(SelectPolyteClusters(inputs, choices));
        return choices.Size();
    };
    const usize all = count(0.0f, 0.0f);
    CHECK(all > 0 && count(0.0f, 501.0f) == all && count(499.0f, 600.0f) == all);
    CHECK(count(0.0f, 499.0f) == 0 && count(501.0f, 600.0f) == 0);
    // 늘 보이는 물체도 거리로는 뺀다.
    scene.candidate.row |= polyte_layout::PolyteAlwaysVisible;
    CHECK(count(0.0f, 499.0f) == 0);
    scene.candidate.row = 0;

    // 둘째 카메라는 300 cm 앞에 있다.
    view.cullCameras[1] = shader::ShaderFloat4{300.0f, 0.0f, 0.0f, 0.0f};
    CHECK(count(0.0f, 201.0f) == 0);
    view.cullCameraCount = 2;
    CHECK(count(0.0f, 201.0f) == all && count(0.0f, 199.0f) == 0);
    CHECK(count(400.0f, 600.0f) == all);
    view.cullCameraCount = 0;
    CHECK(count(0.0f, 10.0f) == all);

    Array<PolyteCullChoice> choices(allocator);
    CHECK(SelectPolyteClusters(scene.Inputs(view), choices).Error() == ErrorCode::CorruptData);
}

// 화면이 요청한 page만 올려도 모두 올렸을 때와 같은 cluster를 고른다. 멀면 일부만 요청한다.
TEST(PolyteCullReference_RequestsWhatTheViewNeeds) {
    SystemAllocator allocator;
    CullScene all(allocator);
    all.Finish();
    AppendCullInstance(all.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    uint32 loaded[2] = {};
    const float distances[] = {2500.0f, 250.0f};
    for (uint32 index = 0; index < 2; ++index) {
        CullScene scene(allocator, false);
        AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
        const PolyteCullView view = MakeCullView(Vec3(-distances[index], 0.0f, 0.0f));
        for (uint32 step = 0; step < 16; ++step) {
            Array<PolyteCullAnswer> answers(allocator);
            REQUIRE(answers.TryResize(scene.streaming.RequestCount()));
            REQUIRE(SelectPolytePageRequests(scene.Inputs(view), answers));
            Array<uint32> words(allocator);
            REQUIRE(words.TryResize(answers.Size()));
            for (usize request = 0; request < words.Size(); ++request) {
                CHECK(answers[request] != PolyteCullAnswer::Maybe);
                words[request] = answers[request] == PolyteCullAnswer::Yes ? 1u : 0u;
            }

            REQUIRE(scene.streaming.SetRequests(words.View()));
            scene.Step();
            scene.source.CompleteAll();
            scene.Step();
        }

        loaded[index] = scene.streaming.Stats().streamingPages;
        CHECK(CheckCullCovers(scene, view) == CheckCullCovers(all, view));
    }

    CHECK(loaded[0] < loaded[1]);
    CHECK(loaded[1] <= all.mesh.PageCount() - all.mesh.encoded.rootPageCount);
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

// 휘어도 고른 cluster들이 한 겹이다: 옮긴 LOD 구가 포함 관계를 지킨다(Renderer 56.10.2절).
TEST(PolyteCullReference_CoversBentMeshes) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.2f, 0.8f));
    RandomStream random(5610);
    const auto between = [&random](double low, double high) {
        return static_cast<float>(low + (high - low) * random.NextDouble01());
    };
    constexpr uint32 Curves = 12;
    RenderSplineMeshDesc splines[Curves + 1] = {BentSphereSpline()};
    for (uint32 index = 1; index <= Curves; ++index) {
        RenderSplineMeshDesc& spline = splines[index];
        spline = StraightSphereSpline();
        // 접선이 0을 지나지 않는 범위다. 그런 곡선은 배율에 상한이 없다.
        for (Vec3* vector : {&spline.startPosition, &spline.endPosition, &spline.startTangent,
                             &spline.endTangent}) {
            const float x = between(-40.0, 40.0);
            const float y = between(-60.0, 60.0);
            *vector = *vector + Vec3(x, y, between(-60.0, 60.0));
        }

        spline.startScale = Vec2(between(0.3, 1.5), between(-1.5, -0.3));
        spline.endScale = Vec2(between(0.3, 1.5), between(-1.5, 1.5));
        spline.endRoll = between(-3.0, 3.0);
        spline.polyteErrorScale = between(0.2, 1.5);
        spline.smoothInterpolation = index % 2 == 0;
    }

    constexpr float Distances[] = {1600.0f, 4000.0f, 20000.0f};
    for (const bool loaded : {false, true}) {
        if (loaded) {
            scene.Finish();
        }

        for (RenderSplineMeshDesc& spline : splines) {
            MeasureSphereSpline(spline);
            scene.Bend(spline);
            for (const float distance : Distances) {
                (void)CheckCullCovers(scene, MakeCullView(Vec3(-distance, 0.0f, 0.0f)));
            }
        }
    }
}

// 상자, 오차, 모서리가 휜 메시의 것이다.
TEST(PolyteCullReference_FollowsTheSpline) {
    SystemAllocator allocator;
    CullScene scene(allocator);
    scene.Finish();
    AppendCullInstance(scene.scene, Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f));
    struct Counts {
        usize chosen = 0;
        usize hardware = 0;
    };

    const auto count = [&](float distance, float occluder) {
        const PolyteCullView view = MakeCullView(Vec3(-distance, 0.0f, 0.0f));
        PolyteCullReferenceInputs inputs = scene.Inputs(view);
        inputs.occluderDepth = occluder;
        Array<PolyteCullChoice> choices(allocator);
        CHECK(SelectPolyteClusters(inputs, choices));
        Counts result;
        result.chosen = choices.Size();
        for (const PolyteCullChoice& choice : choices) {
            result.hardware += choice.hardware == PolyteCullAnswer::Yes ? 1 : 0;
        }

        return result;
    };
    const Counts flat = count(2000.0f, 0.0f);
    const usize finest = count(250.0f, 0.0f).chosen;
    RenderSplineMeshDesc spline = StraightSphereSpline();
    scene.Bend(spline);
    CHECK(count(2000.0f, 0.0f).chosen == flat.chosen);
    CHECK(count(250.0f, 0.0f).chosen == finest);

    // 늘어난 모서리는 하드웨어가 그린다. 오차 배율이 커지면 더 자세한 cluster를 고른다.
    CHECK(flat.hardware == 0);
    spline.polyteMaxStretch = 60.0f;
    scene.Bend(spline);
    CHECK(count(2000.0f, 0.0f).hardware > 0);
    spline.polyteMaxStretch = 1.0f;
    spline.polyteErrorScale = 0.25f;
    scene.Bend(spline);
    const usize coarser = count(2000.0f, 0.0f).chosen;
    spline.polyteErrorScale = 4.0f;
    scene.Bend(spline);
    CHECK(coarser <= flat.chosen && flat.chosen <= count(2000.0f, 0.0f).chosen);
    CHECK(coarser < count(2000.0f, 0.0f).chosen);
    spline.polyteErrorScale = 1.0f;

    // 곡선이 물체를 가림 앞으로(카메라 쪽 400 cm), 화면 밖으로, 카메라 뒤로 옮긴다. 물체의 x축은
    // (0.8, 0.6)이다.
    const float occluder = CullNearPlane / 1700.0f;
    const auto moved = [&](const Vec3& world) {
        RenderSplineMeshDesc shifted = spline;
        const Vec3 local(0.8f * world.x + 0.6f * world.y, -0.6f * world.x + 0.8f * world.y,
                         world.z);
        shifted.startPosition = shifted.startPosition + local;
        shifted.endPosition = shifted.endPosition + local;
        scene.Bend(shifted);
        // 행의 상자는 늘 보이게 둔다: 노드와 cluster의 상자가 답을 정한다.
        scene.scene[GpuSceneBoundsCenterFloat4] = shader::ShaderFloat4{-240.0f, 180.0f, 0.0f, 0.0f};
        scene.scene[GpuSceneBoundsExtentFloat4].x = 3000.0f;
        scene.scene[GpuSceneBoundsExtentFloat4].y = 3000.0f;
        scene.scene[GpuSceneBoundsExtentFloat4].z = 3000.0f;
    };
    moved(Vec3(0.0f, 0.0f, 0.0f));
    CHECK(count(2000.0f, occluder).chosen == 0 && count(2000.0f, 0.0f).chosen > 0);
    moved(Vec3(-400.0f, 0.0f, 0.0f));
    CHECK(count(2000.0f, occluder).chosen > 0);
    moved(Vec3(0.0f, 2600.0f, 0.0f));
    CHECK(count(2000.0f, 0.0f).chosen == 0);
    moved(Vec3(-2400.0f, 0.0f, 0.0f));
    CHECK(count(2000.0f, 0.0f).chosen == 0);

    // 값의 자리가 버퍼를 벗어났다.
    const PolyteCullView view = MakeCullView(Vec3(-2000.0f, 0.0f, 0.0f));
    PolyteCullReferenceInputs inputs = scene.Inputs(view);
    inputs.instanceCustomData = scene.custom.View().Left(scene.custom.Size() - 1);
    Array<PolyteCullChoice> choices(allocator);
    CHECK(SelectPolyteClusters(inputs, choices).Error() == ErrorCode::CorruptData);
}
} // namespace polyte_cull_tests_file
