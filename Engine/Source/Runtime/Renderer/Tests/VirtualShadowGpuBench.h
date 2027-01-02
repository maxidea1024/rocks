#pragma once

#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "FrameShaderLayouts.h"
#include "RendererTestMaterials.h"
#include "VirtualShadowTestSettings.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Platform/Memory.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSharedSlots.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/RendererVirtualShadows.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <Task/WorkerScheduler.h>

// 렌더러의 프레임을 기록 장치로 돌려 가상 그림자의 pass를 보는 시험의 도구다. 물체 셋과 해 하나를
// 화면 하나나 둘에서 그린다. HeapBench로 만든다.
//
//   HeapBench heap;
//   REQUIRE(heap.bench.Get() != nullptr && heap.bench->opened && heap.bench->Start());
//   REQUIRE(heap.bench->Frame());
//   CHECK(heap.bench->Count("Renderer.VirtualShadowMeshes") == 1);
namespace rocks::render::renderer_gpu_virtual_shadow_tests {

constexpr RenderSceneId Scene{33, 1, 0};
constexpr RenderMeshId Mesh{SlotHandle{0, 1}};
constexpr RenderMaterialId Surface{SlotHandle{0, 1}};

constexpr uint32 AllFeatures =
    shader::ShaderFeatureCompute | shader::ShaderFeatureWaveOperations |
    shader::ShaderFeatureVertexViewportLayerOutput | shader::ShaderFeatureTypedUavLoad |
    shader::ShaderFeatureSampleRateShading | shader::ShaderFeaturePixelStorage;

struct Bench {
    // growthRows는 GPU Scene 버퍼의 처음 행 수이자 늘리는 단위다.
    explicit Bench(uint32 features = AllFeatures, uint32 growthRows = GpuSceneGrowthRows) noexcept
        : shaders(graphs.allocator, graphs.device, registry, &frame_shader_layouts::FillFrameLayout,
                  features),
          renderer(graphs.allocator, DescWith(scheduler, growthRows)),
          surface(graphs.allocator, {}) {
        graphs.device.SetRecordsCalls(false);
        graphs.device.SetPixelFormatCaps(static_cast<graphics::PixelFormatCaps>(0xffff));
        graphs.device.MutableCaps().limits.textureSize2D = 16384;
        graphs.device.MutableCaps().limits.texelBufferElements = 1u << 27;
        graphs.device.MutableCaps().limits.storageBufferBytes = uint64{1} << 31;
        graphs.device.MutableCaps().limits.bufferBytes = uint64{1} << 31;
        graphs.device.MutableCaps().limits.emptyPassExtent = 16384;
        graphs.device.SetAcceptsBufferCommands(true);
        renderer.SetMaterialContext(&context.context);
        settings.virtualShadows = PlainVirtualShadowSettings();
        settings.virtualShadows.enabled = true;
        renderer.SetSystemSettings(settings);
        opened = registered && shaders.ready && RegisterRendererSharedConstantSlots(slots);
        slots.Freeze();
        opened = opened && gpu.Open(shaders.set, nullptr, slots);
        renderer.SetVirtualShadowCaps({gpu.HasVirtualShadowShaders()});
        for (uint32 index = 0; index < 2; ++index) {
            ViewDesc& view = views[index];
            view.id = ViewId{SlotHandle{index, 1}};
            view.renderPath = RenderPath::Deferred;
            view.horizontalFov = math::HalfPi<double>;
            view.nearPlane = 10.0;
            view.renderSize = IntVec2(640, 720);
            view.bufferSize = IntVec2(1280, 720);
            view.viewRectMin = IntVec2(index == 0 ? 0 : 640, 0);
        }
    }

    ~Bench() {
        gpu.Close(graphs.device, retired);
    }

    static RendererDesc DescWith(WorkerScheduler& scheduler, uint32 growthRows) noexcept {
        RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = DefaultFrameSlots;
        desc.gpuSceneGrowthRows = growthRows;
        return desc;
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        SystemAllocator allocator;
        Array<const shader::ShaderTypeDesc*> types(allocator);
        if (!frame_shader_layouts::CollectFrameShaders(types)) {
            return false;
        }

        return registry.Register(EngineShaderTypes()) && registry.Register(types.View()) &&
               registry.RegisterVertexInputTypes(EngineVertexInputTypes()) &&
               registry.RegisterVertexInputTypes(RendererVertexInputTypes()) && registry.Freeze();
    }

    // 물체 셋과 해 하나를 더한다.
    // indexBuffer가 null이 아니면 메시가 그것을 쓴다.
    bool Start(RenderHandle indexBuffer = {}) noexcept {
        RenderVertexStreamDesc stream;
        stream.buffer = RenderBufferRef{Buffer().slot};
        stream.stride = 12;
        const RenderMeshSection section{0, 36};
        RenderMeshDesc mesh;
        mesh.streams = Span<const RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer =
            RenderBufferRef{indexBuffer.IsNull() ? Buffer().slot : indexBuffer.slot};
        mesh.sections = Span<const RenderMeshSection>(&section, 1);
        mesh.texCoordCount = 2;
        mesh.vertexCount = 24;
        mesh.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        mesh.bounds.sphereRadius = 86.0;
        const RenderMaterialAdd materialAdds[] = {{Surface, surface.Desc()}};
        const RenderMeshAdd meshAdds[] = {{Mesh, mesh}};
        RenderInstanceAdd adds[3];
        for (uint32 index = 0; index < 3; ++index) {
            RenderInstanceDesc desc;
            desc.mesh = Mesh;
            desc.localToWorld =
                Mat4d::Translation(Vec3d(1000.0, static_cast<double>(index) * 300.0 - 300.0, 0.0));
            desc.sectionMaterials = Span<const RenderMaterialId>(&Surface, 1);
            desc.flags |= RenderInstanceCastShadow;
            adds[index] = {RenderInstanceId{SlotHandle{index, 1}}, desc};
        }

        RenderLightDesc sun;
        sun.kind = RenderLightKind::Directional;
        sun.direction = Vec3d(0.0, 0.0, 1.0);
        sun.tangent = Vec3d(1.0, 0.0, 0.0);
        sun.castShadows = true;
        const RenderLightAdd lightAdds[] = {{RenderLightId{SlotHandle{0, 1}}, sun}};
        SceneChangeList changes;
        changes.materialAdds = materialAdds;
        changes.meshAdds = meshAdds;
        changes.adds = adds;
        changes.lightAdds = lightAdds;
        return Frame(changes);
    }

    // 프레임 하나를 돌고 그 그래프의 pass 이름을 남긴다.
    bool Frame(const SceneChangeList& changes = {}) noexcept {
        passes.Clear();
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.changes = changes;
        packet.views = Span<const ViewDesc>(views, viewCount);
        packet.targetDraws = targetDraws;
        RenderGraph graph(graphs.Next());
        if (!renderer.ApplyFrame(packet, graphs.frame) ||
            !gpu.UploadScene(graphs.device, graphs.handles, Scene)) {
            return false;
        }

        Array<RendererSceneOutput> outputs(graphs.allocator);
        const auto added = gpu.AddScenePasses(graphs.device, graphs.handles, graph, cache, Scene,
                                              outputs, retired);
        for (uint32 index = 0; added && index < graph.PassCount(); ++index) {
            (void)passes.TryPushBack(graph.PassName(GraphPass{index}));
        }

        return added && graph.Execute();
    }

    usize Count(StringView name) const noexcept {
        usize count = 0;
        for (const StringView pass : passes) {
            count += pass == name ? 1u : 0u;
        }

        return count;
    }

    // nth번째(0부터) name의 자리다. 없으면 pass의 수다.
    usize IndexOf(StringView name, usize nth = 0) const noexcept {
        for (usize index = 0; index < passes.Size(); ++index) {
            if (passes[index] == name && nth-- == 0) {
                return index;
            }
        }

        return passes.Size();
    }

    RenderHandle Buffer() noexcept {
        auto reserved = graphs.handles.Reserve(RenderResourceKind::Buffer);
        Bind(reserved.Value());
        return reserved.Value();
    }

    // 기다리던 버퍼가 올라왔다.
    void Bind(RenderHandle handle) noexcept {
        const uint8 zeros[4096] = {};
        graphics::BufferDesc desc;
        desc.size = sizeof(zeros);
        desc.usage = graphics::BufferUsage::Vertex | graphics::BufferUsage::Index;
        auto created = graphs.device.CreateBuffer(desc, zeros);
        (void)graphs.handles.BindBuffer(handle, created.Value());
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders;
    PipelineCache cache{graphs.allocator, graphs.device};
    SharedConstantSlotTable slots;
    Array<RenderHandle> retired{graphs.allocator};
    WorkerScheduler scheduler{graphs.allocator};
    Renderer renderer;
    RendererGpu gpu{graphs.allocator, renderer, RendererGpuDesc{}};
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial surface;
    RendererSystemSettings settings;
    ViewDesc views[2];
    usize viewCount = 1;
    // 프레임에 싣는 render target 그리기다.
    RenderTargetDrawList targetDraws;
    Array<StringView> passes{graphs.allocator};
    bool opened = false;
};

// 렌더러가 커서 스택에 두지 않는다.
struct HeapBench {
    explicit HeapBench(uint32 features = AllFeatures,
                       uint32 growthRows = GpuSceneGrowthRows) noexcept {
        auto made = UniquePtr<Bench>::TryMake(allocator, features, growthRows);
        if (made) {
            bench = Move(made.Value());
        }
    }

    SystemAllocator allocator;
    UniquePtr<Bench> bench;
};

} // namespace rocks::render::renderer_gpu_virtual_shadow_tests
