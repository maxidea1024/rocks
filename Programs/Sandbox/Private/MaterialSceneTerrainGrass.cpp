#include "MaterialSceneTerrainGrass.h"

#include "MaterialSceneTerrainContent.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderTerrainGrassMap.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr uint32 GrassSceneComponents = TerrainSceneComponentGrid * TerrainSceneComponentGrid;
// 이 component만 엔진 기본 머티리얼이다. 출력도 World Position Offset도 없어 그릴 것이 없다.
constexpr uint32 GrassSceneDefaultComponent = 3;
constexpr uint32 GrassSceneSteps = 3;
constexpr uint32 GrassSceneHeightmapStep = 1;
constexpr uint32 GrassSceneViewStep = 2;
// component마다 하나, 없는 component 하나, 첫 component의 다른 값이다. 머티리얼에 없는
// 출력(32개짜리의 뒤쪽)은 0이다. weight가 0개면 높이와 번호만 읽는다.
struct GrassSceneWanted {
    uint32 weightCount = 0;
    bool readsPhysicalMaterial = false;
};

constexpr uint32 GrassSceneMissingRequest = GrassSceneComponents;
constexpr uint32 GrassSceneCountRequest = GrassSceneComponents + 1;
constexpr GrassSceneWanted GrassSceneOthers[] = {
    {0, false},
    {0, true},
    {1, false},
    {2, true},
    {3, false},
    {6, true},
    {render::TerrainGrassMapMaxWeights, false},
};
constexpr uint32 GrassSceneOtherCount =
    static_cast<uint32>(sizeof(GrassSceneOthers) / sizeof(GrassSceneOthers[0]));
constexpr uint32 GrassSceneRequests = GrassSceneCountRequest + GrassSceneOtherCount;
constexpr GrassSceneWanted GrassSceneAll{7, true};
constexpr uint32 GrassSceneVerts = TerrainSceneComponentQuads + 1;
constexpr usize GrassSceneVertexCount = usize{GrassSceneVerts} * GrassSceneVerts;
// 결과를 기다리는 횟수와 간격이다(장치가 끝낸 뒤라 대개 첫 번에 온다).
constexpr uint32 GrassSceneWaitAttempts = 200;
constexpr uint32 GrassSceneWaitMilliseconds = 5;
constexpr int32 GrassSceneViewSize = 64;

// M_TerrainGrass의 상수다: weight = world 위치 × 배율 (+ 치우침), WPO z = 0.1 × world x.
constexpr double GrassPositionScale = 0.0005;
constexpr double GrassPositionBias = 0.5;
constexpr double GrassOffsetScale = 0.1;
// 물리 머티리얼의 weight는 world x와 y에 이 값을 더한 것이다. 정점은 50 cm마다라 두 값이 0이나
// 서로와 같은 정점이 없다. 세 번째 출력은 첫째와 같아 이기지 못한다.
constexpr double GrassPhysicalBiasX = -613.37;
constexpr double GrassPhysicalBiasY = 21.7;
constexpr double GrassHeightPerUnit = 128.0;
constexpr double GrassNormalHalfRange = 127.5;
constexpr double GrassByteMax = 255.0;
// 셰이더의 float 위치와 반올림이 만드는 차이다.
constexpr int32 GrassHeightTolerance = 1;
constexpr int32 GrassWeightTolerance = 1;

// 요청 하나의 결과다.
struct GrassSceneResult {
    explicit GrassSceneResult(Allocator& allocator) noexcept
        : heights(allocator), weights(allocator), physicalMaterials(allocator) {
    }

    bool received = false;
    ErrorCode error = ErrorCode::None;
    Array<uint16> heights;
    Array<uint8> weights;
    Array<uint8> physicalMaterials;
};

GrassSceneWanted GrassSceneWantedOf(uint32 request) noexcept {
    return request >= GrassSceneCountRequest ? GrassSceneOthers[request - GrassSceneCountRequest]
                                             : GrassSceneAll;
}

// 요청이 읽는 component 번호다(없는 component의 요청은 장면에 없는 번호다).
uint32 GrassSceneComponentOf(uint32 request) noexcept {
    return request >= GrassSceneCountRequest ? 0u : request;
}

// 정점 하나에서 weight plane의 CPU 값(0–1)이다. location은 옮기기 전 world 위치다.
double GrassSceneWeightAt(uint32 plane, const Vec3d& location, double normalZ) noexcept {
    switch (plane) {
    case 0:
        return 0.25;
    case 1:
        return location.x * GrassPositionScale;
    case 2:
        return normalZ;
    case 3:
        return location.y * GrassPositionScale + GrassPositionBias;
    case 5:
        return location.z * GrassPositionScale + GrassPositionBias;
    case 6:
        return 0.5;
    default:
        // 4는 연결하지 않은 입력이고, 7부터는 머티리얼에 없는 출력이다.
        return 0.0;
    }
}

// 정점 하나의 물리 머티리얼 번호의 CPU 값이다.
uint8 GrassScenePhysicalMaterialAt(const Vec3d& location) noexcept {
    const double first = location.x + GrassPhysicalBiasX;
    const double second = location.y + GrassPhysicalBiasY;
    if (first <= 0.0 && second <= 0.0) {
        return 0;
    }

    return first >= second ? uint8{1} : uint8{2};
}

// component 하나의 결과가 모든 정점에서 CPU 값과 같은지 본다.
bool CheckGrassSceneComponent(Allocator& allocator, uint32 component,
                              const GrassSceneWanted& wanted,
                              const GrassSceneResult& result) noexcept {
    const uint32 weightCount = wanted.weightCount;
    const usize numberCount = wanted.readsPhysicalMaterial ? GrassSceneVertexCount : 0;
    const uint32 cx = component % TerrainSceneComponentGrid;
    const uint32 cy = component / TerrainSceneComponentGrid;
    Array<uint8> heightmap(allocator);
    if (result.heights.Size() != GrassSceneVertexCount ||
        result.weights.Size() != GrassSceneVertexCount * weightCount ||
        result.physicalMaterials.Size() != numberCount ||
        !FillTerrainSceneHeightmap(cx, cy, heightmap)) {
        return false;
    }

    const uint32 texels = TerrainSceneHeightmapDesc().width;
    int32 worstHeight = 0;
    int32 worstWeight = 0;
    uint32 worstPlane = 0;
    uint32 wrongNumbers = 0;
    for (uint32 y = 0; y < GrassSceneVerts; ++y) {
        for (uint32 x = 0; x < GrassSceneVerts; ++x) {
            const usize vertex = usize{y} * GrassSceneVerts + x;
            const double gridX = static_cast<double>(cx * TerrainSceneComponentQuads + x);
            const double gridY = static_cast<double>(cy * TerrainSceneComponentQuads + y);
            const int32 packed = TerrainScenePackedHeight(gridX, gridY);
            const double local = (static_cast<double>(packed) - 32768.0) / GrassHeightPerUnit;
            const Vec3d location =
                TerrainSceneOrigin + Vec3d(gridX, gridY, local) * TerrainSceneQuadSize;
            // WPO(cm)를 지형 배율로 나눈 만큼 높이가 오른다.
            const double moved = static_cast<double>(packed) + location.x * GrassOffsetScale /
                                                                   TerrainSceneQuadSize *
                                                                   GrassHeightPerUnit;
            const int32 heightError = math::Abs(static_cast<int32>(result.heights[vertex]) -
                                                static_cast<int32>(math::Round(moved)));
            worstHeight = math::Max(worstHeight, heightError);
            if (wanted.readsPhysicalMaterial &&
                result.physicalMaterials[vertex] != GrassScenePhysicalMaterialAt(location)) {
                ++wrongNumbers;
            }

            // 법선은 heightmap byte에서 푼 값이다. subsection 경계 정점은 뒤 subsection의 첫
            // texel을 읽는다.
            const uint32 tx = x + (x >= TerrainSceneSubsectionQuads ? 1u : 0u);
            const uint32 ty = y + (y >= TerrainSceneSubsectionQuads ? 1u : 0u);
            const uint8* const texel = &heightmap[(usize{ty} * texels + tx) * 4];
            const double normalX = static_cast<double>(texel[0]) / GrassNormalHalfRange - 1.0;
            const double normalY = static_cast<double>(texel[3]) / GrassNormalHalfRange - 1.0;
            const double normalZ =
                math::Sqrt(math::Max(1.0 - normalX * normalX - normalY * normalY, 0.0));
            for (uint32 plane = 0; plane < weightCount; ++plane) {
                const double expected =
                    math::Clamp(GrassSceneWeightAt(plane, location, normalZ), 0.0, 1.0);
                const int32 error =
                    math::Abs(static_cast<int32>(
                                  result.weights[usize{plane} * GrassSceneVertexCount + vertex]) -
                              static_cast<int32>(math::Round(expected * GrassByteMax)));
                if (error > worstWeight) {
                    worstWeight = error;
                    worstPlane = plane;
                }
            }
        }
    }

    printf("    scene TG component %u, %u weights%s: height error %d, weight error %d (plane %u), "
           "%u wrong physical materials\n",
           component, weightCount, wanted.readsPhysicalMaterial ? " and physical materials" : "",
           worstHeight, worstWeight, worstPlane, wrongNumbers);
    return worstHeight <= GrassHeightTolerance && worstWeight <= GrassWeightTolerance &&
           wrongNumbers == 0;
}

// step의 요청 번호다(1부터, 겹치지 않는다).
constexpr uint32 GrassSceneRequestNumber(uint32 step, uint32 request) noexcept {
    return step * GrassSceneRequests + request + 1;
}

class TerrainGrassSceneRunner {
public:
    explicit TerrainGrassSceneRunner(const TerrainGrassSceneInput& input) noexcept
        : input_(input), pool_(*input.allocator, *input.device), arena_(*input.allocator),
          cache_(*input.allocator, *input.device), scheduler_(*input.allocator),
          renderer_(*input.allocator, MakeDesc(scheduler_)),
          gpu_(*input.allocator, renderer_, input.gpuDesc) {
    }

    bool Open() noexcept {
        renderer_.SetWireframeFill(input_.device->Caps().features.wireframeFill);
        renderer_.SetMaxTerrainDataElements(input_.device->Caps().limits.texelBufferElements);
        if (!gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots) ||
            !gpu_.InstallMaterialContext(input_.lane->Handles())) {
            return false;
        }

        for (render::RenderHandle& heightmap : heightmaps_) {
            auto handle = input_.lane->Handles().Reserve(render::RenderResourceKind::Texture);
            if (!handle) {
                return false;
            }

            heightmap = handle.Value();
        }

        return true;
    }

    // 예약해 둔 heightmap을 잇는다.
    bool BindHeightmaps() noexcept {
        Array<uint8> pixels(*input_.allocator);
        for (uint32 index = 0; index < GrassSceneComponents; ++index) {
            if (!FillTerrainSceneHeightmap(index % TerrainSceneComponentGrid,
                                           index / TerrainSceneComponentGrid, pixels)) {
                return false;
            }

            auto texture = input_.device->CreateTexture(TerrainSceneHeightmapDesc(), pixels.View());
            if (!texture) {
                return false;
            }

            if (!input_.lane->Handles().BindTexture(heightmaps_[index], texture.Value())) {
                input_.device->Retire(texture.Value());
                return false;
            }

            bound_[index] = true;
        }

        return true;
    }

    // step의 요청을 모두 그리고 결과를 기다린다. results는 GrassSceneRequests개다.
    bool Run(uint32 step, Span<GrassSceneResult> results) noexcept {
        render::RenderMaterialAdd materials[2] = {input_.defaultMaterial, input_.grassMaterial};
        const render::RenderMaterialId grass[1] = {input_.grassMaterial.id};
        const render::RenderMaterialId engineDefault[1] = {input_.defaultMaterial.id};
        const uint8 lodToMaterial[TerrainSceneLastLod + 1] = {};
        render::RenderTerrainAdd terrains[GrassSceneComponents];
        render::RenderTerrainGrassMapRequest requests[GrassSceneRequests];
        for (uint32 index = 0; index < GrassSceneComponents; ++index) {
            terrains[index].id = render::RenderTerrainId{SlotHandle{index, 1}};
            terrains[index].desc = TerrainSceneDesc(
                index % TerrainSceneComponentGrid, index / TerrainSceneComponentGrid,
                heightmaps_[index],
                Span<const render::RenderMaterialId>(
                    index == GrassSceneDefaultComponent ? engineDefault : grass, 1),
                Span<const uint8>(lodToMaterial, TerrainSceneLastLod + 1));
        }

        for (uint32 index = 0; index < GrassSceneRequests; ++index) {
            requests[index].request = GrassSceneRequestNumber(step, index);
            requests[index].terrain =
                render::RenderTerrainId{SlotHandle{GrassSceneComponentOf(index), 1}};
            const GrassSceneWanted wanted = GrassSceneWantedOf(index);
            requests[index].weightCount = wanted.weightCount;
            requests[index].readsPhysicalMaterial = wanted.readsPhysicalMaterial;
        }

        render::ViewDesc view;
        view.id = render::ViewId{SlotHandle{0, 1}};
        view.cameraLocation = Vec3d(100.0, 0.0, 0.0);
        view.renderSize = IntVec2(GrassSceneViewSize, GrassSceneViewSize);
        view.bufferSize = view.renderSize;
        render::RendererFramePacket packet;
        packet.scene = TerrainGrassSceneId;
        packet.terrainGrassMaps =
            Span<const render::RenderTerrainGrassMapRequest>(requests, GrassSceneRequests);
        if (step == GrassSceneViewStep) {
            packet.views = Span<const render::ViewDesc>(&view, 1);
        }

        if (step == 0) {
            packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(materials, 2);
            packet.changes.engineDefaultMaterial = input_.defaultMaterial.id;
            packet.changes.terrainAdds =
                Span<const render::RenderTerrainAdd>(terrains, GrassSceneComponents);
        }

        return Draw(packet) && Receive(step, results);
    }

    void Close() noexcept {
        Array<render::RenderHandle> closed(*input_.allocator);
        gpu_.Close(*input_.device, closed);
        for (const render::RenderHandle handle : closed) {
            Retire(handle);
        }

        for (uint32 index = 0; index < GrassSceneComponents; ++index) {
            if (bound_[index]) {
                Retire(heightmaps_[index]);
            } else if (!heightmaps_[index].IsNull() &&
                       input_.lane->Handles().BeginRetire(heightmaps_[index])) {
                // 텍스처를 잇지 못한 예약이다.
                (void)input_.lane->Handles().Remove(heightmaps_[index]);
            }
        }
    }

private:
    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        return desc;
    }

    bool Draw(const render::RendererFramePacket& packet) noexcept {
        graphics::Device& device = *input_.device;
        render::RenderHandleTable& handles = input_.lane->Handles();
        ++frame_;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        Array<render::RenderHandle> retired(*input_.allocator);
        bool ok = false;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(*input_.allocator);
            ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
                 gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                     .IsOk() &&
                 outputs.Size() == packet.views.Size();
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene TG graph error: %.*s\n",
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        // 렌더 lane 처리기(RendererLaneScenes)가 프레임 끝에 하는 일이다.
        gpu_.PostTerrainGrassReadbacks(
            *input_.lane, ok, Span<const render::RendererFramePacket>(&packet, 1), retired);
        ok = device.WaitIdle().IsOk() && ok;
        for (const render::RenderHandle handle : retired) {
            Retire(handle);
        }

        return ok;
    }

    bool Receive(uint32 step, Span<GrassSceneResult> results) noexcept {
        Array<render::RenderNotice> notices(*input_.allocator);
        uint32 count = 0;
        bool ok = true;
        for (uint32 attempt = 0; attempt < GrassSceneWaitAttempts && count < results.Size();
             ++attempt) {
            if (attempt != 0) {
                platform::SleepFor(GrassSceneWaitMilliseconds);
            }

            notices.Clear();
            if (!input_.lane->Drain(render::RenderDrainReason::Test) ||
                !input_.lane->Notices().TakeAll(notices)) {
                return false;
            }

            for (const render::RenderNotice& notice : notices) {
                render::TerrainGrassMapTag tag;
                if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
                    !render::DecodeTerrainGrassMapTag(notice.value, tag)) {
                    continue;
                }

                const uint32 index = tag.request - GrassSceneRequestNumber(step, 0);
                auto blob = input_.lane->TakeReadback(notice.frame);
                if (index >= results.Size() || results[index].received || !blob ||
                    notice.error != ErrorCode::None) {
                    ok = false;
                    continue;
                }

                GrassSceneResult& result = results[index];
                result.received = true;
                result.error = tag.error;
                ++count;
                if (tag.error == ErrorCode::None) {
                    const GrassSceneWanted wanted = GrassSceneWantedOf(index);
                    ok = render::DecodeTerrainGrassMap(
                             blob.Value().View(),
                             {GrassSceneVerts, wanted.weightCount, wanted.readsPhysicalMaterial},
                             result.heights, result.weights, result.physicalMaterials)
                             .IsOk() &&
                         ok;
                }
            }
        }

        return ok && count == results.Size();
    }

    void Retire(render::RenderHandle handle) noexcept {
        auto retired = handle.IsNull()
                           ? Result<render::RenderHandleTable::RetiredResource>::Failure(
                                 ErrorCode::StaleHandle)
                           : input_.lane->Handles().BeginRetire(handle);
        if (!retired) {
            return;
        }

        render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
        if (!input_.removals->TryPushBack(handle)) {
            printf("    scene TG could not record a retired render handle\n");
        }
    }

    const TerrainGrassSceneInput& input_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    render::RenderHandle heightmaps_[GrassSceneComponents] = {};
    bool bound_[GrassSceneComponents] = {};
    uint64 frame_ = 0;
};

// 준비된 프레임의 결과다.
bool CheckGrassSceneResults(Allocator& allocator, Span<const GrassSceneResult> results) noexcept {
    bool ok = results[GrassSceneMissingRequest].error == ErrorCode::NotFound &&
              results[GrassSceneDefaultComponent].error == ErrorCode::Unsupported;
    for (uint32 index = 0; index < GrassSceneRequests; ++index) {
        if (index == GrassSceneMissingRequest || index == GrassSceneDefaultComponent) {
            continue;
        }

        if (results[index].error != ErrorCode::None) {
            printf("    scene TG request %u failed: %s\n", index,
                   ErrorCodeName(results[index].error));
            ok = false;
            continue;
        }

        ok = CheckGrassSceneComponent(allocator, GrassSceneComponentOf(index),
                                      GrassSceneWantedOf(index), results[index]) &&
             ok;
    }

    return ok;
}

// heightmap이 없는 프레임의 결과다. 없는 component와 그릴 것이 없는 머티리얼의 답이 함께 오면
// 장면을 기록했고 머티리얼도 판정한 것이므로, 나머지가 기다리는 것은 heightmap이다.
bool CheckGrassSceneWaits(Span<const GrassSceneResult> results) noexcept {
    bool ok = true;
    for (uint32 index = 0; index < GrassSceneRequests; ++index) {
        const ErrorCode expected = index == GrassSceneMissingRequest     ? ErrorCode::NotFound
                                   : index == GrassSceneDefaultComponent ? ErrorCode::Unsupported
                                                                         : ErrorCode::NotReady;
        if (results[index].error != expected) {
            printf("    scene TG request %u: %s, expected %s\n", index,
                   ErrorCodeName(results[index].error), ErrorCodeName(expected));
            ok = false;
        }
    }

    return ok;
}

} // namespace

void RunTerrainGrassScene(const TerrainGrassSceneInput& input,
                          void (*check)(bool, const char*) noexcept) noexcept {
    Allocator& allocator = *input.allocator;
    TerrainGrassSceneRunner runner(input);
    const bool opened = runner.Open();
    check(opened, "scene TG opens its renderer");
    for (uint32 step = 0; opened && step < GrassSceneSteps; ++step) {
        Array<GrassSceneResult> results(allocator);
        bool ready = true;
        for (uint32 index = 0; ready && index < GrassSceneRequests; ++index) {
            ready = results.TryPushBack(GrassSceneResult(allocator)).IsOk();
        }

        if (step == GrassSceneHeightmapStep) {
            ready = ready && runner.BindHeightmaps();
        }

        const bool drawn = ready && runner.Run(step, results.View());
        check(drawn, "scene TG gets one result for every grass map request");
        if (!drawn) {
            break;
        }

        if (step < GrassSceneHeightmapStep) {
            check(CheckGrassSceneWaits(results.View()),
                  "a terrain grass map waits for its heightmap");
        } else {
            check(CheckGrassSceneResults(allocator, results.View()),
                  step == GrassSceneViewStep
                      ? "the terrain grass maps are the same in a frame with a view"
                      : "the terrain grass maps hold the material weights, the physical materials "
                        "and the moved heights");
        }
    }

    runner.Close();
}

} // namespace sandbox
