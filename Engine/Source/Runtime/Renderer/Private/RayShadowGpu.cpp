#include <Renderer/RayShadowGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RaySceneShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RayShadowPasses.h"

namespace rocks::render {

namespace {

TraceScopeName RayShadowPassName("Renderer.RayShadow");

bool HasRayShadowInputs(const RayShadowInputs& inputs) noexcept {
    return !inputs.scene.scene.IsNull() && !inputs.scene.geometries.IsNull() &&
           !inputs.scene.triangles.IsNull() && inputs.bindings != nullptr &&
           !inputs.depth.IsNull() && !inputs.gbufferA.IsNull() && !inputs.gbufferB.IsNull() &&
           !inputs.gbufferD.IsNull() && !inputs.subsurfaceProfileAtlas.IsNull() &&
           !inputs.lightData.IsNull() && inputs.renderSize.x > 0 && inputs.renderSize.y > 0 &&
           !inputs.lights.IsEmpty() && inputs.lights.Size() <= RayShadowMaxLights;
}

// CS 하나를 연다.
Result<void>
OpenRayShadowStage(Allocator& allocator, ShaderSet& shaders, const SharedConstantSlotTable& slots,
                   const shader::ShaderTypeName& type, const shader::ShaderParameterLayout& layout,
                   const graphics::PipelineBindingNames& names, RayShadowStage& out) noexcept {
    auto pass = post_pass::OpenPass(allocator, shaders, type, 0, layout, names);
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    if (!shaders.EntryFeaturesSupported(pass.Value().entry)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(pass.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}", type.name,
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.pass = Move(pass.Value());
    out.slots = slotMap.Value();
    return Result<void>::Success();
}

} // namespace

graphics::PipelineBindingNames RayShadowStageNames(const char* output,
                                                   const char* secondOutput) noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RaySceneName;
    names.bufferViews[1] = RayGeometriesName;
    names.bufferViews[2] = RayTrianglesName;
    names.bufferViews[3] = RayShadowLightDataName;
    names.writableTextures[0] = output;
    names.writableTextures[1] = secondOutput;
    return names;
}

Result<post_pass::PassTarget> CreateRayShadowLayers(RenderGraph& graph, IntVec2 size, uint32 layers,
                                                    graphics::PixelFormat format,
                                                    const char* name) noexcept {
    using Out = Result<post_pass::PassTarget>;
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.arraySize = layers;
    desc.format = format;
    desc.usage = graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, name);
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    auto write =
        post_pass::CreateMipView(graph, texture.Value(), 0, graphics::ViewAccess::ReadWrite);
    if (!write) {
        return Out::Failure(write.Error());
    }

    post_pass::PassTarget target;
    target.texture = texture.Value();
    target.write = write.Value();
    return Out::Success(target);
}

RayShadowTraceConstants MakeRayShadowTraceConstants(const RayShadowLight& light, uint32 layer,
                                                    const RayShadowSettings& settings) noexcept {
    const uint32 flags = (light.transmission ? RayShadowTransmission : 0u) |
                         (settings.twoSided ? RayShadowTwoSided : 0u) |
                         (settings.acceptFirstHit ? RayShadowAcceptFirstHit : 0u);
    RayShadowTraceConstants constants{};
    constants.rayShadowControl = shader::ShaderUint4{light.lightIndex, light.samples, layer, flags};
    constants.rayShadowBias =
        shader::ShaderFloat4{settings.normalBias, settings.selfIntersectionDistance,
                             settings.subsurfaceDistance, light.sourceScale};
    constants.rayShadowFade =
        shader::ShaderFloat4{settings.subsurfaceFadeStart, settings.subsurfaceFadeEnd,
                             settings.polyteErrorScale, settings.polyteErrorMaxDistance};
    return constants;
}

Result<void> OpenRayShadow(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots, RayShadowShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        shader::ShaderParameterLayout layout;
        graphics::PipelineBindingNames names;
        RayShadowStage RayShadowShaders::* stage;
    };
    const Request requests[] = {
        {RayShadowTraceComputeType, shader::ShaderParameterLayoutOf<RayShadowTraceParameters>(),
         RayShadowStageNames(RayShadowMaskOutputName, RayShadowDistanceOutputName),
         &RayShadowShaders::trace},
        {RayShadowSurfaceComputeType, shader::ShaderParameterLayoutOf<RayShadowSurfaceParameters>(),
         RayShadowStageNames(RayShadowSurfaceOutputName), &RayShadowShaders::surface},
        {RayShadowPrepareComputeType, shader::ShaderParameterLayoutOf<RayShadowPrepareParameters>(),
         RayShadowStageNames(RayShadowSignalOutputName), &RayShadowShaders::prepare},
        {RayShadowFilterComputeType, shader::ShaderParameterLayoutOf<RayShadowFilterParameters>(),
         RayShadowStageNames(RayShadowSignalOutputName), &RayShadowShaders::filter},
        {RayShadowTemporalComputeType,
         shader::ShaderParameterLayoutOf<RayShadowTemporalParameters>(),
         RayShadowStageNames(RayShadowSignalOutputName), &RayShadowShaders::temporal},
        {RayShadowResolveComputeType, shader::ShaderParameterLayoutOf<RayShadowResolveParameters>(),
         RayShadowStageNames(RayShadowMaskOutputName), &RayShadowShaders::resolve}};
    RayShadowShaders opened;
    for (const Request& request : requests) {
        if (auto stage = OpenRayShadowStage(allocator, shaders, slots, request.type, request.layout,
                                            request.names, opened.*request.stage);
            !stage) {
            return stage;
        }
    }

    // Polyte가 없는 집합에는 이 CS만 없다. 그때 그림자는 고정 거리를 쓴다.
    if (auto stage =
            OpenRayShadowStage(allocator, shaders, slots, RayShadowSurfaceErrorComputeType,
                               shader::ShaderParameterLayoutOf<RayShadowSurfaceErrorParameters>(),
                               RayShadowSurfaceErrorNames(), opened.surfaceError);
        !stage && stage.Error() != ErrorCode::NotFound) {
        return stage;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RayShadowTargets> AddRayShadowPasses(RenderGraph& graph, PipelineCache& cache,
                                            ShaderSet& shaders, const RayShadowShaders& opened,
                                            const RayShadowInputs& inputs) noexcept {
    using Out = Result<RayShadowTargets>;
    if (!opened.IsOpen() || !HasRayShadowInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 layers = static_cast<uint32>(inputs.lights.Size());
    auto mask = CreateRayShadowLayers(graph, inputs.renderSize, layers, RayShadowMaskFormat,
                                      "RayShadowMask");
    auto distance = CreateRayShadowLayers(graph, inputs.renderSize, layers, RayShadowDistanceFormat,
                                          "RayShadowDistance");
    auto* parameters = graph.AllocateParameters<RayShadowTraceParameters>();
    if (!mask || !distance || parameters == nullptr) {
        return Out::Failure(!mask       ? mask.Error()
                            : !distance ? distance.Error()
                                        : ErrorCode::OutOfMemory);
    }

    auto surfaceError = AddRayShadowSurfaceErrorPass(graph, cache, shaders, opened, inputs);
    if (!surfaceError) {
        return Out::Failure(surfaceError.Error());
    }

    // 어긋남이 없는 view는 배율 0으로 알리고, 셰이더가 읽지 않는 자리에 깊이를 묶는다.
    RayShadowSettings settings = inputs.settings;
    if (surfaceError.Value().IsNull()) {
        settings.polyteErrorScale = 0.0f;
    }

    parameters->rayShadowSurfaceError.texture =
        surfaceError.Value().IsNull() ? inputs.depth : surfaceError.Value();
    parameters->rayScene.view = inputs.scene.scene;
    parameters->rayGeometries.view = inputs.scene.geometries;
    parameters->rayTriangles.view = inputs.scene.triangles;
    parameters->rayShadowLightData.view = inputs.lightData;
    parameters->sceneDepth.texture = inputs.depth;
    parameters->gbufferA.texture = inputs.gbufferA;
    parameters->gbufferB.texture = inputs.gbufferB;
    parameters->gbufferD.texture = inputs.gbufferD;
    parameters->subsurfaceProfileAtlas.texture = inputs.subsurfaceProfileAtlas;
    parameters->rayShadowMaskOutput.view = mask.Value().write;
    parameters->rayShadowDistanceOutput.view = distance.Value().write;
    for (uint32 layer = 0; layer < layers; ++layer) {
        const RayShadowTraceConstants constants =
            MakeRayShadowTraceConstants(inputs.lights[layer], layer, settings);
        if (auto traced = engine_compute::AddSharedDispatch(
                graph, cache, shaders, opened.trace.pass.entry, *opened.trace.pass.map,
                RayShadowStageNames(RayShadowMaskOutputName, RayShadowDistanceOutputName),
                parameters, constants, *inputs.bindings, opened.trace.slots,
                post_pass::GroupsOf(inputs.renderSize), RayShadowPassName);
            !traced) {
            return Out::Failure(traced.Error());
        }
    }

    return AddRayShadowDenoisePasses(graph, cache, shaders, opened, inputs, mask.Value().texture,
                                     distance.Value().texture);
}

Result<GraphTexture> CreateRayShadowMaskEmpty(RenderGraph& graph) noexcept {
    // 광선을 추적하지 않는 장치도 만든다. OpenGL ES는 RG16Float에 쓰지 못하므로 마스크의 형식을
    // 쓰지 않는다. 셰이더는 폭만 보고 값을 읽지 않는다.
    return post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                      "RayShadowMaskEmpty",
                                      graphics::TextureDimension::Texture2DArray);
}

} // namespace rocks::render
