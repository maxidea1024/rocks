#include <Renderer/PostVisualizeMotionGpu.h>

#include "PostPassHelpers.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderTypes.h>

// 움직임 가시화 PS 둘(Docs/Design/Renderer 51.6.8절 PP3d·PP3e)이다.
namespace rocks::render {

namespace {

TraceScopeName VisualizeMotionBlurPassName("Renderer.VisualizeMotionBlur");
TraceScopeName VisualizeReprojectionPassName("Renderer.VisualizeReprojection");

constexpr uint32 MaxReads = 4;

struct Read {
    GraphTexture texture;
    uint32 slot = 0;
};

Result<void> OpenShader(ShaderSet& shaders, shader::ShaderTypeName type, bool readsColor,
                        VisualizeMotionShader& out) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer post chain needs {Type} in the engine shader set (recook the engine "
                   "shaders): {Error}",
                   type.name, ErrorCodeName(entry.Error()));
        return Result<void>::Failure(entry.Error());
    }

    auto request = FullscreenPipelineRequest(shaders, entry.Value(), PostLdrFormat);
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry.Value());
    if (!request || layout == nullptr) {
        Log::Error(LogRenderer, "Renderer motion visualization pipeline request failed ({Type})",
                   type.name);
        return Result<void>::Failure(!request ? request.Error() : ErrorCode::NotFound);
    }

    VisualizeMotionShader shader;
    shader.request = request.Value();
    auto block = graphics::FindConstantBufferSlot(*layout, VisualizeMotionBlockName);
    if (!block) {
        Log::Error(LogRenderer, "Renderer post shader {Type} has no constant block {Name}: {Error}",
                   type.name, VisualizeMotionBlockName, ErrorCodeName(block.Error()));
        return Result<void>::Failure(block.Error());
    }

    shader.block = block.Value();
    struct Slot {
        const char* name;
        uint32* slot;
        bool used;
    };
    const Slot slots[] = {{VisualizeSceneDepthName, &shader.depthSlot, true},
                          {VisualizeSceneVelocityName, &shader.velocitySlot, true},
                          {VisualizeSceneColorName, &shader.colorSlot, readsColor},
                          {VisualizePreviousColorName, &shader.previousSlot, readsColor}};
    for (const Slot& slot : slots) {
        if (!slot.used) {
            continue;
        }

        auto found = graphics::FindTextureSlot(*layout, slot.name);
        if (!found) {
            Log::Error(LogRenderer, "Renderer post shader {Type} has no texture {Name}: {Error}",
                       type.name, slot.name, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        *slot.slot = found.Value();
    }

    out = shader;
    return Result<void>::Success();
}

VisualizeMotionConstants MakeConstants(const VisualizeMotionSource& source, IntVec2 size) noexcept {
    VisualizeMotionConstants constants{};
    constants.depthRect = {source.rectMin.x, source.rectMin.y, source.rectSize.x,
                           source.rectSize.y};
    constants.target = {static_cast<float>(size.x), static_cast<float>(size.y), 1.0f, 1.0f};
    constants.options = {0, 0, source.orthographic ? 1 : 0, source.velocity.IsNull() ? 0 : 1};
    constants.clipToPrevClip = ToShaderMatrix(source.clipToPrevClip);
    constants.clipToTranslatedWorld = ToShaderMatrix(Mat4d::Identity());
    return constants;
}

Result<void> AddPass(RenderGraph& graph, PipelineCache& cache, TraceScopeName& name,
                     const VisualizeMotionShader& shader, const Read (&reads)[MaxReads],
                     uint32 readCount, const VisualizeMotionConstants& constants,
                     GraphTexture output, IntVec2 size, graphics::PixelFormat format) noexcept {
    struct Record {
        Read reads[MaxReads];
        uint32 readCount;
        uint32 block;
        IntVec2 size;
        VisualizeMotionConstants constants;
    };
    Record record{};
    record.readCount = readCount;
    record.block = shader.block;
    record.size = size;
    record.constants = constants;
    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < readCount; ++index) {
        record.reads[index] = reads[index];
        // 같은 텍스처를 두 자리로 읽을 수 있다(이전 색이 없는 재투영).
        bool repeated = false;
        for (uint32 before = 0; before < index; ++before) {
            repeated |= reads[before].texture == reads[index].texture;
        }

        if (!repeated) {
            accesses.Texture(reads[index].texture, graphics::ResourceAccess::SrvGraphics);
        }
    }

    GraphColorTarget target;
    target.texture = output;
    target.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(target);
    auto added = graph.AddFullscreenPass(
        name, GraphPassFlags::None, accesses, cache,
        post_pass::WithColorFormat(shader.request, format),
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(graphics::Viewport{0.0f, 0.0f, static_cast<float>(record.size.x),
                                                    static_cast<float>(record.size.y), 0.0f, 1.0f});
            commands.SetScissor(graphics::ScissorRect{0, 0, static_cast<uint32>(record.size.x),
                                                      static_cast<uint32>(record.size.y)});
            for (uint32 index = 0; index < record.readCount; ++index) {
                commands.SetTexture(graphics::ShaderStage::Pixel, record.reads[index].slot,
                                    pass.Texture(record.reads[index].texture));
            }

            if (!commands.SetConstantData(
                    graphics::ShaderStage::Pixel, record.block,
                    Span<const uint8>(reinterpret_cast<const uint8*>(&record.constants),
                                      sizeof(record.constants)))) {
                Log::Error(LogRenderer, "Renderer motion visualization constants could not be set");
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

// velocity가 없으면 셰이더가 읽지 않는 1 × 1 텍스처를 묶는다.
Result<GraphTexture> VelocityOrEmpty(RenderGraph& graph, GraphTexture velocity) noexcept {
    if (!velocity.IsNull()) {
        return Result<GraphTexture>::Success(velocity);
    }

    graphics::TextureDesc desc;
    desc.width = 1;
    desc.height = 1;
    desc.format = graphics::PixelFormat::RG16Float;
    desc.usage = graphics::TextureUsage::Sampled;
    auto texture = graph.CreateTexture(desc, "VisualizeMotionEmptyVelocity");
    if (!texture) {
        return texture;
    }

    static constexpr uint8 Zero[4] = {};
    if (auto uploaded = graph.UploadTexture(texture.Value(), 0, Span<const uint8>(Zero, 4));
        !uploaded) {
        return Result<GraphTexture>::Failure(uploaded.Error());
    }

    return texture;
}

} // namespace

Result<void> OpenVisualizeMotion(ShaderSet& shaders, VisualizeMotionShaders& out) noexcept {
    if (auto opened = OpenShader(shaders, VisualizeMotionBlurPixelType, false, out.motionBlur);
        !opened) {
        return opened;
    }

    return OpenShader(shaders, VisualizeReprojectionPixelType, true, out.reprojection);
}

Result<void> AddVisualizeMotionBlurPass(RenderGraph& graph, PipelineCache& cache,
                                        const VisualizeMotionShaders& opened,
                                        const VisualizeMotionSource& source,
                                        const MotionBlurVisualization& visualization,
                                        GraphTexture output, IntVec2 size,
                                        graphics::PixelFormat format) noexcept {
    auto velocity = VelocityOrEmpty(graph, source.velocity);
    if (!velocity) {
        return Result<void>::Failure(velocity.Error());
    }

    VisualizeMotionConstants constants = MakeConstants(source, size);
    constants.options.x = visualization.mode;
    constants.options.y = visualization.debugInformation ? 1 : 0;
    constants.worldOrigin = {visualization.worldOrigin.x, visualization.worldOrigin.y,
                             visualization.worldOrigin.z, 0.0f};
    constants.clipToTranslatedWorld = ToShaderMatrix(visualization.clipToTranslatedWorld);
    const VisualizeMotionShader& shader = opened.motionBlur;
    const Read reads[MaxReads] = {{source.depth, shader.depthSlot},
                                  {velocity.Value(), shader.velocitySlot}};
    return AddPass(graph, cache, VisualizeMotionBlurPassName, shader, reads, 2, constants, output,
                   size, format);
}

Result<void> AddVisualizeReprojectionPass(RenderGraph& graph, PipelineCache& cache,
                                          const VisualizeMotionShaders& opened,
                                          const VisualizeMotionSource& source,
                                          const VisualizeReprojectionInputs& inputs,
                                          GraphTexture output, IntVec2 size,
                                          graphics::PixelFormat format) noexcept {
    auto velocity = VelocityOrEmpty(graph, source.velocity);
    if (!velocity) {
        return Result<void>::Failure(velocity.Error());
    }

    VisualizeMotionConstants constants = MakeConstants(source, size);
    constants.target.z = static_cast<float>(inputs.previousSize.x);
    constants.target.w = static_cast<float>(inputs.previousSize.y);
    const VisualizeMotionShader& shader = opened.reprojection;
    const Read reads[MaxReads] = {{source.depth, shader.depthSlot},
                                  {velocity.Value(), shader.velocitySlot},
                                  {inputs.color, shader.colorSlot},
                                  {inputs.previous, shader.previousSlot}};
    return AddPass(graph, cache, VisualizeReprojectionPassName, shader, reads, 4, constants, output,
                   size, format);
}

} // namespace rocks::render
