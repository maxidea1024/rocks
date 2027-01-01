#include "../../RenderBase/Tests/CapturedLogs.h"
#include "../../RenderBase/Tests/ParameterLayoutFill.h"
#include "../../RenderBase/Tests/RegistryShaderSet.h"
#include "../../RenderGraph/Tests/GraphTestSupport.h"
#include "FrameShaderLayouts.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolumeShadowGpu.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RendererSharedSlots.h>
#include <Renderer/TranslucencyLightingVolume.h>
#include <Renderer/TranslucencyLightingVolumeGpu.h>
#include <Renderer/VirtualShadowReads.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCore/ShaderFormatTypes.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// 반투명 조명 볼륨의 광원 주입 pass를 기록 장치로 넣는 시험이다(Docs/Design/Renderer 52.6절). 이
// pass는 셰이더가 읽는 자원을 자원 지도로 모으므로, 쓰지 않는 기능의 자리도 빈 자원을 받아야 한다.
// 그림의 값은 실제 장치의 자기 시험이 본다.
namespace rocks::render::translucency_volume_inject_pass_tests {

using renderer_test::CapturedLogs;

constexpr int32 Dim = 8;

// 주입 셰이더가 실제로 읽는 광원 자원이다(forwardLight 묶음의 나머지는 컴파일이 뺀다).
constexpr StringView InjectedLightResources[] = {
    "forwardLight_lightData",          "forwardLight_shadowAtlas",
    "forwardLight_virtualShadowPages", "forwardLight_virtualShadowPool",
    "forwardLight_lightProfileAtlas",  "forwardLight_lightProfileAtlasSampler",
};

bool IsUnreadByInject(StringView name) noexcept {
    // 표지 목록은 표지 퍼뮤테이션만 읽는다.
    if (name == "translucencyVolumeMarkedVoxels") {
        return true;
    }

    if (!frame_shader_layouts::StartsWith(name, "forwardLight")) {
        return false;
    }

    for (const StringView read : InjectedLightResources) {
        if (name == read) {
            return false;
        }
    }

    return true;
}

bool FillLayout(const shader::ShaderTypeDesc& type, shader::ShaderBindingLayout& layout) noexcept {
    if (!testing::FillParameterLayout(type, layout)) {
        return false;
    }

    if (StringView(type.name) != TranslucencyLightingVolumeInjectComputeType.name) {
        return true;
    }

    for (usize index = layout.resources.Size(); index-- > 0;) {
        if (IsUnreadByInject(layout.resources[index].name)) {
            (void)layout.resources.TryRemoveAt(index);
        }
    }

    return true;
}

// 볼륨의 compute 셰이더만 담은 집합과 입력이다.
struct Bench {
    Bench() noexcept
        : shaders(graphs.allocator, graphs.device, registry, &FillLayout,
                  shader::ShaderFeatureCompute | shader::ShaderFeatureTypedUavLoad,
                  shader::ShaderRenderPathDeferred) {
        graphs.device.SetPixelFormatCaps(static_cast<graphics::PixelFormatCaps>(0xffff));
        graphs.device.SetAcceptsBufferCommands(true);
        opened = registered && shaders.ready && RegisterRendererSharedConstantSlots(slots);
        slots.Freeze();
        opened = opened &&
                 OpenTranslucencyLightingVolume(graphs.allocator, shaders.set, slots, volume) &&
                 volume.IsOpen() && Bind("View", view, ViewConstants{}) &&
                 Bind("TranslucencyLightingVolume", space, TranslucencyLightingVolumeConstants{}) &&
                 Bind("CloudShadowSampling", clouds, CloudShadowSamplingConstants{});
    }

    static bool Register(shader::ShaderTypeRegistry& registry) noexcept {
        SystemAllocator allocator;
        Array<const shader::ShaderTypeDesc*> types(allocator);
        for (const shader::ShaderTypeDesc* type : RendererShaderTypes()) {
            const bool used =
                type->stage == shader::ShaderStageCompute &&
                (frame_shader_layouts::StartsWith(type->name, "TranslucencyLightingVolume") ||
                 frame_shader_layouts::StartsWith(type->name, "TranslucencyVolumeMark"));
            if (used && !types.TryPushBack(type)) {
                return false;
            }
        }

        return registry.Register(EngineShaderTypes()) && registry.Register(types.View()) &&
               registry.Freeze();
    }

    template <typename Constants>
    bool Bind(StringView name, ConstantBlock& block, const Constants& values) noexcept {
        return block.Initialize() && block.SetStruct(values) && block.Commit(graphs.device) &&
               bindings.Bind(name, &block);
    }

    // 1×1×1이거나 1×1인 검은 텍스처다.
    static GraphTexture Black(RenderGraph& graph, graphics::TextureDimension dimension,
                              graphics::PixelFormat format) noexcept {
        graphics::TextureDesc desc;
        desc.dimension = dimension;
        desc.width = 1;
        desc.height = 1;
        desc.format = format;
        desc.usage = graphics::TextureUsage::Sampled;
        auto texture = graph.CreateTexture(desc, "Black");
        const uint8 zeros[16] = {};
        const usize bytes = format == graphics::PixelFormat::R32Float ? 4 : 16;
        return texture && graph.UploadTexture(texture.Value(), 0, Span<const uint8>(zeros, bytes))
                   ? texture.Value()
                   : GraphTexture{};
    }

    // 광원 항목 하나를 첫 cascade에 넣는다.
    Result<TranslucencyLightingVolumeTextures> Inject(RenderGraph& graph,
                                                      const VirtualShadowReads& reads) noexcept {
        using graphics::PixelFormat;
        using graphics::TextureDimension;
        using Out = Result<TranslucencyLightingVolumeTextures>;
        const shader::ShaderFloat4 rows[8] = {};
        const auto cleared =
            AddTranslucencyLightingVolumeClearPass(graph, cache, shaders.set, volume, Dim);
        const auto lights = UploadFloat4Buffer(graph, rows, "Lights");
        const auto maps = CreateHeterogeneousVolumeShadowMapEmpty(graph);
        const auto avsm = CreateHeterogeneousVolumeShadowAvsmEmpty(graph);
        TranslucencyLightingVolumeInjection injection(graphs.allocator);
        TranslucencyLightingVolumeInjectDispatch dispatch;
        dispatch.entryCount = 1;
        if (!cleared || !lights || !maps || !avsm ||
            !injection.entries.TryResize(TranslucencyLightingVolumeInjectEntryUints) ||
            !injection.dispatches.TryPushBack(dispatch)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        TranslucencyLightingVolumeInjectInputs inputs;
        inputs.lightData = lights.Value();
        inputs.shadowAtlas = Black(graph, TextureDimension::Texture2D, PixelFormat::R32Float);
        inputs.virtualShadows = reads;
        inputs.lightProfileAtlas =
            Black(graph, TextureDimension::Texture2DArray, PixelFormat::RGBA32Float);
        for (GraphTexture& map : inputs.cloudShadowMaps) {
            map = Black(graph, TextureDimension::Texture2D, PixelFormat::RGBA32Float);
        }

        inputs.heterogeneousVolumeShadowMaps = maps.Value();
        inputs.heterogeneousVolumeShadowAvsm = avsm.Value();
        inputs.volumeLightmapConstants = lights.Value();
        inputs.volumeLightmapStack =
            Black(graph, TextureDimension::Texture3D, PixelFormat::RGBA32Float);
        inputs.bindings = &bindings;
        inputs.injection = &injection;
        return AddTranslucencyLightingVolumeInjectPasses(graph, cache, shaders.set, volume,
                                                         cleared.Value(), Dim, inputs);
    }

    testing::GraphBench graphs;
    shader::ShaderTypeRegistry registry{graphs.allocator};
    bool registered = Register(registry);
    testing::RegistryShaderSet shaders;
    PipelineCache cache{graphs.allocator, graphs.device};
    SharedConstantSlotTable slots;
    TranslucencyLightingVolumeShaders volume;
    ConstantBlock view{graphs.allocator, shader::ShaderParameterLayoutOf<ViewConstants>(),
                       ConstantBlockLifetime::PerFrame};
    ConstantBlock space{graphs.allocator,
                        shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeConstants>(),
                        ConstantBlockLifetime::PerFrame};
    ConstantBlock clouds{graphs.allocator,
                         shader::ShaderParameterLayoutOf<CloudShadowSamplingConstants>(),
                         ConstantBlockLifetime::PerFrame};
    SharedConstantBindings bindings{slots};
    bool opened = false;
};

// 가상 그림자를 쓰지 않는 화면이다. 빈 표와 빈 풀로도 pass가 들어가고 자원이 묶인다.
TEST(TranslucencyLightingVolumeInject_AcceptsAViewWithoutVirtualShadows) {
    CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    Bench bench;
    REQUIRE(bench.opened);
    RenderGraph graph(bench.graphs.Next());
    const auto reads = CreateEmptyVirtualShadowReads(graph);
    REQUIRE(reads);
    const auto injected = bench.Inject(graph, reads.Value());
    REQUIRE(injected);
    const auto exported = graph.ExportTexture(injected.Value().ambient[0]);
    REQUIRE(exported);
    REQUIRE(graph.Execute());
    CHECK(logs.CountAll(LogLevel::Error) == 0);
}

// 풀이 null이면 pass를 거절한다. 조용히 다른 값을 읽지 않는다.
TEST(TranslucencyLightingVolumeInject_RejectsANullShadowPool) {
    Bench bench;
    REQUIRE(bench.opened);
    RenderGraph graph(bench.graphs.Next());
    auto reads = CreateEmptyVirtualShadowReads(graph);
    REQUIRE(reads);
    reads.Value().pool = GraphTexture{};
    const auto injected = bench.Inject(graph, reads.Value());
    CHECK(!injected && injected.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::render::translucency_volume_inject_pass_tests
