#include "LightGridSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGrid.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s light grid: %s\n", backendName, what);
    }
}

// 큰 월드 카메라 위치다(translated world 정밀도 — 광원 위치는 카메라 상대로 올라간다).
constexpr double CameraX = 1073741824.5;
// 넓힌 참조의 상대 여유다(GPU float 경계가 CPU double보다 넉넉할 수 있는 만큼).
constexpr double WideMargin = -render::LightGridReferenceMargin;

render::RenderLightDesc PointLight(const Vec3d& offset, double radius) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Point;
    desc.position = Vec3d(CameraX, 0.0, 0.0) + offset;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.attenuationRadius = radius;
    return desc;
}

render::RenderLightDesc SpotLight(const Vec3d& offset, const Vec3d& facing, double radius,
                                  double outerDegrees) noexcept {
    render::RenderLightDesc desc = PointLight(offset, radius);
    desc.kind = render::RenderLightKind::Spot;
    desc.direction = -facing;
    const Vec3d helper = math::Abs(facing.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    desc.tangent = (helper - desc.direction * Dot(helper, desc.direction)).TryNormalize().Value();
    desc.cosOuterCone = static_cast<float>(math::Cos(math::DegreesToRadians(outerDegrees)));
    desc.invCosConeDifference = 8.0f;
    return desc;
}

// 셀 목록(GPU)에 항목 light(local 광원 또는 반사 capture 번호)가 있는가다. headerCells는 머리
// 수(가상 셀 — capture가 있으면 셀 × 2)다.
bool ListHas(Span<const uint32> grid, uint32 headerCells, uint32 start, uint32 count,
             uint32 light) noexcept {
    for (uint32 entry = 0; entry < count; ++entry) {
        if (grid[headerCells * render::LightGridHeaderUints + start + entry] == light) {
            return true;
        }
    }

    return false;
}

struct GridTally {
    uint32 overflowCells = 0;
    uint32 missing = 0;
    uint32 extra = 0;
    uint32 badStarts = 0;
    uint32 badOverflow = 0;
};

// view 하나의 grid readback을 CPU 참조와 대조한다.
GridTally CompareGrid(const render::RenderView& view, const render::ViewLightGrid& lightGrid,
                      Span<const uint32> grid, Allocator& allocator) noexcept {
    GridTally tally;
    const render::LightGridLayout& layout = lightGrid.layout;
    // 머리 수다(반사 capture가 있으면 셀 × 2 — 뒤 벌은 capture 목록, Renderer 30.3절 RS7b3).
    const uint32 cells = layout.VirtualCellCount();
    render::LightGridReference strict(allocator);
    render::LightGridReference wide(allocator);
    if (!render::BuildLightGridReference(view, lightGrid, render::LightGridReferenceMargin,
                                         strict) ||
        !render::BuildLightGridReference(view, lightGrid, WideMargin, wide)) {
        ++tally.missing;
        return tally;
    }

    uint32 expectedStart = 0;
    for (uint32 cell = 0; cell < cells; ++cell) {
        const uint32 start = grid[cell * render::LightGridHeaderUints];
        const uint32 packed = grid[cell * render::LightGridHeaderUints + 1];
        const bool overflow = (packed & render::LightGridOverflowBit) != 0;
        const uint32 count = packed & ~render::LightGridOverflowBit;
        tally.badStarts += start == expectedStart ? 0u : 1u;
        const bool expectedOverflow =
            start > layout.listCapacity || count > layout.listCapacity - start;
        tally.badOverflow += overflow == expectedOverflow ? 0u : 1u;
        expectedStart = start + count;
        if (overflow) {
            ++tally.overflowCells;
            continue;
        }

        // 엄격 참조 ⊆ GPU 목록.
        for (uint32 entry = 0; entry < strict.counts[cell]; ++entry) {
            const uint32 light = strict.indices[strict.starts[cell] + entry];
            tally.missing += ListHas(grid, cells, start, count, light) ? 0u : 1u;
        }

        // GPU 목록 ⊆ 넓힌 참조.
        for (uint32 entry = 0; entry < count; ++entry) {
            const uint32 light = grid[cells * render::LightGridHeaderUints + start + entry];
            bool found = false;
            for (uint32 wideEntry = 0; wideEntry < wide.counts[cell]; ++wideEntry) {
                found = found || wide.indices[wide.starts[cell] + wideEntry] == light;
            }

            tally.extra += found ? 0u : 1u;
        }
    }

    return tally;
}

// 한 시나리오: packet을 적용하고 view마다 광원 데이터·grid를 export·readback해 대조한다.
struct Scenario {
    const char* label = "";
    Span<const render::RenderLightAdd> lights;
    // 반사 capture(30.3절 RS7b3 — 머리 두 벌·capture 목록 대조)다.
    Span<const render::RenderReflectionCaptureAdd> captures;
    Span<const render::ViewDesc> views;
    // 셀당 용량(넘침 시나리오는 작다).
    uint32 maxLightsPerCell = render::LightGridDefaultMaxLightsPerCell;
    uint32 maxCapturesPerCell = render::LightGridDefaultMaxReflectionCapturesPerCell;
    bool expectOverflow = false;
    // light grid pixel size와 grid 버퍼 상한(0이면 장치 값)이다.
    uint32 pixelSize = render::LightGridDefaultPixelSize;
    uint32 maxEntries = 0;
    bool expectRaised = false;
};

void RunScenario(graphics::Device& device, Allocator& allocator, render::ShaderSet& set,
                 const Scenario& scenario) noexcept {
    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::PipelineCache cache(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    desc.lightGrid.maxLightsPerCell = scenario.maxLightsPerCell;
    desc.lightGrid.maxReflectionCapturesPerCell = scenario.maxCapturesPerCell;
    // 반사 capture는 한 프레임에 모두 찍는다(셰이딩 목록에 모두 들어간다 — 30.3절).
    desc.reflectionCapturesPerFrame = 0;
    desc.lightGrid.pixelSize = scenario.pixelSize;
    desc.maxLightGridEntries =
        scenario.maxEntries != 0 ? scenario.maxEntries : device.Caps().limits.texelBufferElements;
    render::Renderer renderer(allocator, desc);
    render::RendererGpu gpu(allocator, renderer);
    Check(gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
          "the renderer opens with the engine shader set");
    const render::RenderSceneId scene{2, 1, 0};
    render::RendererFramePacket packet;
    packet.scene = scene;
    packet.views = scenario.views;
    packet.changes.lightAdds = scenario.lights;
    packet.changes.reflectionCaptureAdds = scenario.captures;
    constexpr usize MaxViews = 4;
    render::RenderHandle dataHandles[MaxViews] = {};
    render::RenderHandle gridHandles[MaxViews] = {};
    Array<render::RenderHandle> retired(allocator);
    bool ok = false;
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        Array<render::RendererSceneOutput> outputs(allocator);
        ok = renderer.ApplyFrame(packet, 1).IsOk() &&
             gpu.UploadScene(device, handles, scene).IsOk() &&
             gpu.AddScenePasses(device, handles, graph, cache, scene, outputs, retired).IsOk() &&
             outputs.Size() == scenario.views.Size() && outputs.Size() <= MaxViews;
        Check(ok, "the light scene applies and adds its passes");
        for (usize index = 0; ok && index < outputs.Size(); ++index) {
            auto data =
                graph.ExportBuffer(outputs[index].lightData, graphics::ResourceAccess::SrvCompute);
            auto grid =
                graph.ExportBuffer(outputs[index].lightGrid, graphics::ResourceAccess::SrvCompute);
            ok = data && grid;
            dataHandles[index] = data ? data.Value() : render::RenderHandle{};
            gridHandles[index] = grid ? grid.Value() : render::RenderHandle{};
        }

        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        Check(executed.IsOk(), "the light grid graph executes");
        if (!executed && ok) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        ok = executed.IsOk();
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the light grid frame");
    uint32 overflowCells = 0;
    for (usize index = 0; ok && index < scenario.views.Size(); ++index) {
        const render::RenderViewResult& result = renderer.Views()[index];
        const render::ViewLightGrid& lightGrid = result.lightGrid;
        Check(lightGrid.pixelSizeRaised == scenario.expectRaised,
              scenario.expectRaised ? "the small grid limit raises the pixel size"
                                    : "the pixel size is kept");
        // 광원 데이터 = CPU 묶음.
        const usize dataCount =
            lightGrid.forwardLightData.IsEmpty() ? 1 : lightGrid.forwardLightData.Size();
        Array<shader::ShaderFloat4> data(allocator);
        auto dataBuffer = handles.Buffer(dataHandles[index]);
        const bool dataRead = dataBuffer && data.TryResize(dataCount) &&
                              device
                                  .ReadBuffer(dataBuffer.Value(), 0,
                                              Span<uint8>(reinterpret_cast<uint8*>(data.Data()),
                                                          dataCount * sizeof(shader::ShaderFloat4)))
                                  .IsOk();
        Check(dataRead, "the light data reads back");
        if (dataRead && !lightGrid.forwardLightData.IsEmpty()) {
            Check(memcmp(data.Data(), lightGrid.forwardLightData.Data(),
                         dataCount * sizeof(shader::ShaderFloat4)) == 0,
                  "the uploaded light data equals the CPU packing");
        }

        Check(lightGrid.captureCount == scenario.captures.Size() &&
                  lightGrid.layout.headerSets == (scenario.captures.IsEmpty() ? 1u : 2u),
              "every reflection capture is assigned and the capture headers follow");
        // grid 버퍼다(local 광원·capture 0개면 (0, 0) 머리 하나).
        const bool emptyGrid = lightGrid.localCount == 0 && lightGrid.captureCount == 0;
        const usize gridCount =
            emptyGrid ? render::LightGridHeaderUints : lightGrid.layout.GridElements();
        Array<uint32> grid(allocator);
        auto gridBuffer = handles.Buffer(gridHandles[index]);
        const bool gridRead = gridBuffer && grid.TryResize(gridCount) &&
                              device
                                  .ReadBuffer(gridBuffer.Value(), 0,
                                              Span<uint8>(reinterpret_cast<uint8*>(grid.Data()),
                                                          gridCount * sizeof(uint32)))
                                  .IsOk();
        Check(gridRead, "the light grid reads back");
        if (!gridRead) {
            continue;
        }

        if (emptyGrid) {
            Check(grid[0] == 0 && grid[1] == 0, "a view without local lights has an empty grid");
            continue;
        }

        const GridTally tally = CompareGrid(result.view, lightGrid, grid.View(), allocator);
        if (tally.missing != 0 || tally.extra != 0 || tally.badStarts != 0 ||
            tally.badOverflow != 0) {
            printf("    %s view %u: missing %u, extra %u, bad starts %u, bad overflow %u\n",
                   scenario.label, static_cast<uint32>(index), tally.missing, tally.extra,
                   tally.badStarts, tally.badOverflow);
        }

        Check(tally.badStarts == 0, "cell starts are the exclusive prefix of cell counts");
        Check(tally.badOverflow == 0, "the overflow bit marks exactly the cells past capacity");
        Check(tally.missing == 0, "every cell list holds the strict CPU reference lights");
        Check(tally.extra == 0, "every cell list is inside the widened CPU reference");
        overflowCells += tally.overflowCells;
    }

    if (ok) {
        Check(scenario.expectOverflow ? overflowCells > 0 : overflowCells == 0,
              scenario.expectOverflow ? "the small list capacity overflows some cells"
                                      : "the default list capacity does not overflow");
    }

    Array<render::RenderHandle> removals(allocator);
    const auto retire = [&](render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            (void)removals.TryPushBack(handle);
        }
    };
    for (usize index = 0; index < MaxViews; ++index) {
        retire(dataHandles[index]);
        retire(gridHandles[index]);
    }

    for (const render::RenderHandle handle : retired) {
        retire(handle);
    }

    Array<render::RenderHandle> closed(allocator);
    gpu.Close(device, closed);
    for (const render::RenderHandle handle : closed) {
        retire(handle);
    }

    Check(device.WaitIdle().IsOk(), "the device finishes the light grid cleanup");
    for (const render::RenderHandle handle : removals) {
        Check(handles.Remove(handle).IsOk(), "retired handles are removed after GPU completion");
    }

    Check(handles.Count() == 0, "the handle table is empty after the light grid scenario");
}

} // namespace

uint32 RunLightGridChecks(const char* name, graphics::Device& device,
                          Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    // view: 원근 192×108(타일로 나눠떨어지지 않음), 직교 128², view 사각형 offset이 있는 원근.
    render::ViewDesc views[3];
    for (uint32 index = 0; index < 3; ++index) {
        views[index].id = render::ViewId{SlotHandle{index, 1}};
        views[index].cameraLocation = Vec3d(CameraX, 0.0, 0.0);
        views[index].renderSize = IntVec2(192, 108);
        views[index].bufferSize = IntVec2(192, 108);
        // 정확 대조라 jitter가 없어야 한다(29.9절 — 기본 AA는 TAA).
        views[index].post.antiAliasing = render::AntiAliasingMethod::None;
    }

    views[1].projection = render::ViewProjection::Orthographic;
    views[1].orthoWidth = 4000.0;
    views[1].orthoFarPlane = 8000.0;
    views[1].renderSize = IntVec2(128, 128);
    views[1].bufferSize = IntVec2(128, 128);
    views[2].renderSize = IntVec2(150, 90);
    views[2].bufferSize = IntVec2(170, 100);
    views[2].viewRectMin = IntVec2(10, 6);

    const Vec3d spotFacing = Vec3d(1.0, 0.25, -0.1).TryNormalize().Value();
    const render::RenderLightAdd lights[] = {
        {render::RenderLightId{SlotHandle{0, 1}}, PointLight(Vec3d(800.0, 150.0, -60.0), 300.0)},
        {render::RenderLightId{SlotHandle{1, 1}}, PointLight(Vec3d(3000.0, -900.0, 200.0), 700.0)},
        {render::RenderLightId{SlotHandle{2, 1}},
         SpotLight(Vec3d(200.0, 0.0, 0.0), spotFacing, 2000.0, 25.0)},
        {render::RenderLightId{SlotHandle{3, 1}},
         SpotLight(Vec3d(1500.0, 300.0, 0.0), Vec3d(0.0, -1.0, 0.0), 900.0, 60.0)},
        {render::RenderLightId{SlotHandle{4, 1}}, PointLight(Vec3d(-500.0, 0.0, 0.0), 400.0)},
        {render::RenderLightId{SlotHandle{5, 1}}, PointLight(Vec3d(6000.0, 0.0, 0.0), 5000.0)}};

    Scenario normal;
    normal.label = "lights";
    normal.lights = lights;
    normal.views = views;
    RunScenario(device, allocator, *set, normal);

    // 셀당 용량 1과 모든 셀에 닿는 광원 셋이다(앞 셀부터 차고 뒤가 넘친다).
    const render::RenderLightAdd wideLights[] = {
        {render::RenderLightId{SlotHandle{0, 1}}, PointLight(Vec3d(0.0, 0.0, 0.0), 100000.0)},
        {render::RenderLightId{SlotHandle{1, 1}}, PointLight(Vec3d(50.0, 0.0, 0.0), 100000.0)},
        {render::RenderLightId{SlotHandle{2, 1}}, PointLight(Vec3d(0.0, 50.0, 0.0), 100000.0)}};
    Scenario overflow = normal;
    overflow.label = "overflow";
    overflow.lights = wideLights;
    overflow.views = Span<const render::ViewDesc>(views, 1);
    overflow.maxLightsPerCell = 1;
    overflow.expectOverflow = true;
    RunScenario(device, allocator, *set, overflow);

    // 세 단계 scan(pixel 8, 640×360, 32단 = 115,200셀 → 900 → 8 → 1 그룹).
    render::ViewDesc wideView = views[0];
    wideView.renderSize = IntVec2(640, 360);
    wideView.bufferSize = IntVec2(640, 360);
    Scenario threeLevels = normal;
    threeLevels.label = "three scan levels";
    threeLevels.views = Span<const render::ViewDesc>(&wideView, 1);
    threeLevels.pixelSize = 8;
    RunScenario(device, allocator, *set, threeLevels);

    // grid 버퍼 상한 100,000: 115,200셀 × 3이 넘어 pixel 16(29,440셀)으로 올린다.
    Scenario raised = threeLevels;
    raised.label = "raised pixel size";
    raised.maxEntries = 100000;
    raised.expectRaised = true;
    RunScenario(device, allocator, *set, raised);

    // local 광원이 없는 view(directional만).
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    sun.color = Vec3d(1.0, 1.0, 1.0);
    const render::RenderLightAdd sunOnly[] = {{render::RenderLightId{SlotHandle{0, 1}}, sun}};
    Scenario directional;
    directional.label = "directional only";
    directional.lights = sunOnly;
    directional.views = Span<const render::ViewDesc>(views, 1);
    RunScenario(device, allocator, *set, directional);

    // 반사 capture(30.3절 RS7b3): 겹친 sphere 둘·box 하나·먼 sphere 하나 — 광원과 함께,
    // directional만인 장면과 함께(local 0 — capture 머리만으로 grid를 만든다).
    render::RenderReflectionCaptureAdd captures[4];
    const Vec3d captureOffsets[4] = {Vec3d(900.0, 100.0, 0.0), Vec3d(1100.0, -200.0, 50.0),
                                     Vec3d(2500.0, 400.0, -100.0), Vec3d(9000.0, 0.0, 0.0)};
    const double captureRadii[4] = {500.0, 1500.0, 0.0, 800.0};
    for (uint32 index = 0; index < 4; ++index) {
        captures[index].id = render::RenderReflectionCaptureId{SlotHandle{index, 1}};
        captures[index].desc.position = Vec3d(CameraX, 0.0, 0.0) + captureOffsets[index];
        captures[index].desc.influenceRadius = captureRadii[index];
    }

    // box는 scale (600, 300, 200)이다(영향 반경 |scale| — UE).
    captures[2].desc.shape = render::RenderReflectionCaptureShape::Box;
    captures[2].desc.boxScales = Vec3d(600.0, 300.0, 200.0);
    captures[2].desc.influenceRadius = captures[2].desc.boxScales.Length();
    captures[2].desc.worldToBox = Mat4d::Scale(Vec3d(1.0 / 600.0, 1.0 / 300.0, 1.0 / 200.0));
    Scenario withCaptures = normal;
    withCaptures.label = "reflection captures";
    withCaptures.captures = captures;
    RunScenario(device, allocator, *set, withCaptures);

    // 목록은 광원과 capture가 함께 쓴다. 두 한도를 줄여 넘치면 capture 셀도 넘친 표지와 빈 목록을
    // 맞게 쓴다(53.12절).
    Scenario overflowCaptures = overflow;
    overflowCaptures.label = "reflection captures with overflow";
    overflowCaptures.captures = captures;
    overflowCaptures.maxCapturesPerCell = 1;
    RunScenario(device, allocator, *set, overflowCaptures);

    Scenario capturesOnly = directional;
    capturesOnly.label = "reflection captures without local lights";
    capturesOnly.captures = captures;
    RunScenario(device, allocator, *set, capturesOnly);

    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
