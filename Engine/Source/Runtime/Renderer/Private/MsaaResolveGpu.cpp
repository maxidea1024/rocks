#include <Renderer/MsaaResolveGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <Renderer/MsaaResolve.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>

// MSAA resolve·표본 펼치기 pass다(Docs/Design/Renderer 31.4절 RS8a).
namespace rocks::render {

namespace {

TraceScopeName MsaaResolveDepthPassName("Renderer.MsaaResolveDepth");
TraceScopeName MsaaResolveColorPassName("Renderer.MsaaResolveColor");
TraceScopeName MsaaUnpackPassName("Renderer.MsaaUnpack");
TraceScopeName DepthToColorCopyPassName("Renderer.DepthToColorCopy");
TraceScopeName DepthCopyPassName("Renderer.DepthCopy");

// 엔진 MSAA PS 하나의 퍼뮤테이션 둘을 찾는다.
Result<void> FindMsaaEntries(ShaderSet& shaders, const shader::ShaderTypeName& type,
                             uint32 (&entries)[MsaaShaderSampleCountCount]) noexcept {
    for (const int32 samples : MsaaShaderSampleCounts) {
        const uint32 permutation = MsaaSampleCountPermutation(static_cast<uint32>(samples));
        auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, permutation);
        if (!entry) {
            Log::Error(LogRenderer,
                       "Renderer MSAA resolve needs {Type} ({Samples} samples) in the engine "
                       "shader set (recook the engine shaders): {Error}",
                       type.name, samples, ErrorCodeName(entry.Error()));
            return Result<void>::Failure(entry.Error());
        }

        entries[permutation] = entry.Value();
    }

    return Result<void>::Success();
}

// 항목의 텍스처 slot이다(없으면 NotFound — 셰이더가 이름을 버렸으면 쿠킹이 오래됐다).
Result<uint32> MsaaTextureSlot(ShaderSet& shaders, uint32 entry, StringView name) noexcept {
    const shader::ShaderBindingLayout* layout = shaders.BindingLayout(entry);
    if (layout == nullptr) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return graphics::FindTextureSlot(*layout, name);
}

graphics::Viewport RectViewport(IntVec2 min, IntVec2 size) noexcept {
    return graphics::Viewport{static_cast<float>(min.x),
                              static_cast<float>(min.y),
                              static_cast<float>(size.x),
                              static_cast<float>(size.y),
                              0.0f,
                              1.0f};
}

graphics::ScissorRect RectScissor(IntVec2 min, IntVec2 size) noexcept {
    return graphics::ScissorRect{static_cast<uint32>(min.x), static_cast<uint32>(min.y),
                                 static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
}

bool IsResolvableSampleCount(uint32 samples) noexcept {
    return samples == 2 || samples == 4;
}

bool IsOpened(const uint32 (&entries)[MsaaShaderSampleCountCount]) noexcept {
    for (const uint32 entry : entries) {
        if (entry == NoShaderSetEntry) {
            return false;
        }
    }

    return true;
}

// 색 대상 없이 깊이를 덮어쓰는 상태다(비교 Always).
void SetDepthOnlyState(GraphicsPipelineRequest& pipeline, graphics::PixelFormat format) noexcept {
    pipeline.state.colorTargetCount = 0;
    pipeline.state.colorFormats[0] = graphics::PixelFormat::Unknown;
    pipeline.state.depthFormat = format;
    pipeline.state.depthStencil.depthTest = true;
    pipeline.state.depthStencil.depthWrite = true;
    pipeline.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
}

Result<void> AddDepthResolvePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                 const MsaaResolveShaders& opened,
                                 const MsaaResolveInputs& inputs) noexcept {
    const bool velocity = !inputs.velocitySource.IsNull();
    const uint32 permutation = MsaaSampleCountPermutation(inputs.sampleCount);
    const uint32 pixel =
        velocity ? opened.depthVelocityPixel[permutation] : opened.depthPixel[permutation];
    auto request = FullscreenPipelineRequest(shaders, pixel, inputs.velocityFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    // 깊이 비교 Always·쓰기(UE ResolveSceneDepth). 스텐실은 대상 clear 0이 그대로 남는다.
    GraphicsPipelineRequest pipeline = request.Value();
    const graphics::PixelFormat velocityFormat = pipeline.state.colorFormats[0];
    SetDepthOnlyState(pipeline, inputs.depthFormat);
    if (velocity) {
        pipeline.state.colorTargetCount = 1;
        pipeline.state.colorFormats[0] = velocityFormat;
    }

    auto depthSlot = MsaaTextureSlot(shaders, pixel, MsaaResolveDepthName);
    auto velocitySlot = velocity ? MsaaTextureSlot(shaders, pixel, MsaaResolveVelocityName)
                                 : Result<uint32>::Success(0u);
    if (!depthSlot || !velocitySlot) {
        Log::Error(LogRenderer, "Renderer MSAA depth resolve shader has no {Texture} texture",
                   !depthSlot ? MsaaResolveDepthName : MsaaResolveVelocityName);
        return Result<void>::Failure(!depthSlot ? depthSlot.Error() : velocitySlot.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.depthSource, graphics::ResourceAccess::SrvGraphics);
    GraphDepthTarget depth;
    depth.texture = inputs.depthTarget;
    depth.depthLoad = GraphLoadAction::Clear;
    depth.stencilLoad = GraphLoadAction::Clear;
    accesses.DepthTarget(depth);
    if (velocity) {
        accesses.Texture(inputs.velocitySource, graphics::ResourceAccess::SrvGraphics);
        GraphColorTarget color;
        color.texture = inputs.velocityTarget;
        color.load = GraphLoadAction::Clear;
        color.clear = graphics::ClearColor{RendererVelocityNotWrittenMarker, 0.0f, 0.0f, 0.0f};
        accesses.ColorTarget(color);
    }

    const graphics::Viewport viewport = RectViewport(inputs.viewRectMin, inputs.renderSize);
    const graphics::ScissorRect scissor = RectScissor(inputs.viewRectMin, inputs.renderSize);
    const GraphTexture depthSource = inputs.depthSource;
    const GraphTexture velocitySource = inputs.velocitySource;
    const uint32 depthTexture = depthSlot.Value();
    const uint32 velocityTexture = velocitySlot.Value();
    auto added = graph.AddFullscreenPass(
        MsaaResolveDepthPassName, GraphPassFlags::None, accesses, cache, pipeline,
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, depthTexture,
                                pass.Texture(depthSource));
            if (velocity) {
                commands.SetTexture(graphics::ShaderStage::Pixel, velocityTexture,
                                    pass.Texture(velocitySource));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AddColorResolvePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                 const MsaaResolveShaders& opened,
                                 const MsaaResolveInputs& inputs) noexcept {
    const uint32 pixel = opened.colorPixel[MsaaSampleCountPermutation(inputs.sampleCount)];
    auto request = FullscreenPipelineRequest(shaders, pixel, inputs.colorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    auto slot = MsaaTextureSlot(shaders, pixel, MsaaResolveColorName);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer MSAA color resolve shader has no {Texture} texture",
                   MsaaResolveColorName);
        return Result<void>::Failure(slot.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.colorSource, graphics::ResourceAccess::SrvGraphics);
    GraphColorTarget color;
    color.texture = inputs.colorTarget;
    color.load = GraphLoadAction::Clear;
    color.clear = inputs.colorClear;
    accesses.ColorTarget(color);
    const graphics::Viewport viewport = RectViewport(inputs.viewRectMin, inputs.renderSize);
    const graphics::ScissorRect scissor = RectScissor(inputs.viewRectMin, inputs.renderSize);
    const GraphTexture source = inputs.colorSource;
    const uint32 texture = slot.Value();
    auto added = graph.AddFullscreenPass(
        MsaaResolveColorPassName, GraphPassFlags::None, accesses, cache, request.Value(),
        [=](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(viewport);
            commands.SetScissor(scissor);
            commands.SetTexture(graphics::ShaderStage::Pixel, texture, pass.Texture(source));
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<void> OpenDepthCopies(ShaderSet& shaders, MsaaResolveShaders& out) noexcept {
    const auto open = [&shaders](const shader::ShaderTypeName& type,
                                 uint32& entry) noexcept -> Result<void> {
        auto found = shaders.FindEntry(type.hash, shader::NoVertexInputType);
        if (!found) {
            Log::Error(LogRenderer,
                       "Renderer depth copy needs {Type} in the engine shader set (recook the "
                       "engine shaders): {Error}",
                       type.name, ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        entry = found.Value();
        return Result<void>::Success();
    };

    auto color = open(CopyDepthToColorPixelType, out.copyDepthToColorPixel);
    auto depth = open(CopyDepthPixelType, out.copyDepthPixel);
    if (!color) {
        return color;
    }

    return depth;
}

Result<void> OpenMsaaResolve(ShaderSet& shaders, MsaaResolveShaders& out) noexcept {
    MsaaResolveShaders opened;
    if (auto found = FindMsaaEntries(shaders, MsaaResolveColorPixelType, opened.colorPixel);
        !found) {
        return found;
    }

    if (auto found = FindMsaaEntries(shaders, MsaaResolveDepthPixelType, opened.depthPixel);
        !found) {
        return found;
    }

    if (auto found =
            FindMsaaEntries(shaders, MsaaResolveDepthVelocityPixelType, opened.depthVelocityPixel);
        !found) {
        return found;
    }

    if (auto found = FindMsaaEntries(shaders, MsaaUnpackColorPixelType, opened.unpackColorPixel);
        !found) {
        return found;
    }

    if (auto found = FindMsaaEntries(shaders, MsaaUnpackDepthPixelType, opened.unpackDepthPixel);
        !found) {
        return found;
    }

    if (auto found = OpenDepthCopies(shaders, opened); !found) {
        return found;
    }

    out = opened;
    return Result<void>::Success();
}

Result<void> AddMsaaResolvePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const MsaaResolveShaders& opened,
                                  const MsaaResolveInputs& inputs) noexcept {
    const bool color = !inputs.colorSource.IsNull();
    const bool depth = !inputs.depthSource.IsNull();
    const bool velocity = !inputs.velocitySource.IsNull();
    const char* problem = nullptr;
    if (!IsResolvableSampleCount(inputs.sampleCount)) {
        problem = "the sample count is not 2 or 4";
    } else if (inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.viewRectMin.x < 0 ||
               inputs.viewRectMin.y < 0) {
        problem = "the view rectangle is empty or starts below zero";
    } else if (velocity && !depth) {
        problem = "a velocity source needs a depth source";
    } else if (velocity && inputs.velocityTarget.IsNull()) {
        problem = "the velocity target is missing";
    } else if (color && inputs.colorTarget.IsNull()) {
        problem = "the color target is missing";
    } else if (color && !IsOpened(opened.colorPixel)) {
        problem = "the color resolve shaders are not opened";
    } else if (depth && inputs.depthTarget.IsNull()) {
        problem = "the depth target is missing";
    } else if (depth && inputs.depthFormat == graphics::PixelFormat::Unknown) {
        problem = "the depth format is unknown";
    } else if (depth && (!IsOpened(opened.depthPixel) || !IsOpened(opened.depthVelocityPixel))) {
        problem = "the depth resolve shaders are not opened";
    }

    if (problem != nullptr) {
        Log::Error(LogRenderer,
                   "Renderer MSAA resolve passes rejected ({Samples} samples): {Problem}",
                   inputs.sampleCount, StringView(problem));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (depth) {
        if (auto added = AddDepthResolvePass(graph, cache, shaders, opened, inputs); !added) {
            return added;
        }
    }

    if (color) {
        return AddColorResolvePass(graph, cache, shaders, opened, inputs);
    }

    return Result<void>::Success();
}

Result<GraphTexture> AddMsaaUnpackPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const MsaaResolveShaders& opened,
                                       const MsaaUnpackInputs& inputs) noexcept {
    const uint32(&entries)[MsaaShaderSampleCountCount] =
        inputs.depth ? opened.unpackDepthPixel : opened.unpackColorPixel;
    const char* problem = nullptr;
    if (!IsResolvableSampleCount(inputs.sampleCount)) {
        problem = "the sample count is not 2 or 4";
    } else if (inputs.size.x <= 0 || inputs.size.y <= 0) {
        problem = "the source size is empty";
    } else if (inputs.source.IsNull()) {
        problem = "the source texture is missing";
    } else if (!IsOpened(entries)) {
        problem = "the unpack shaders are not opened";
    }

    if (problem != nullptr) {
        Log::Error(LogRenderer, "Renderer MSAA unpack pass rejected ({Samples} samples): {Problem}",
                   inputs.sampleCount, StringView(problem));
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    const graphics::PixelFormat format =
        inputs.depth ? graphics::PixelFormat::R32Float : inputs.targetFormat;
    const uint32 pixel = entries[MsaaSampleCountPermutation(inputs.sampleCount)];
    auto request = FullscreenPipelineRequest(shaders, pixel, format);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    const StringView name = inputs.depth ? MsaaUnpackDepthName : MsaaUnpackColorName;
    auto slot = MsaaTextureSlot(shaders, pixel, name);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer MSAA unpack shader has no {Texture} texture",
                   inputs.depth ? MsaaUnpackDepthName : MsaaUnpackColorName);
        return Result<GraphTexture>::Failure(slot.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.size.x) * inputs.sampleCount;
    desc.height = static_cast<uint32>(inputs.size.y);
    desc.format = format;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, "MsaaUnpacked");
    if (!target) {
        return target;
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(inputs.source, graphics::ResourceAccess::SrvGraphics);
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(color);
    const GraphTexture source = inputs.source;
    const uint32 texture = slot.Value();
    auto added = graph.AddFullscreenPass(
        MsaaUnpackPassName, GraphPassFlags::None, accesses, cache, request.Value(),
        [=](GraphPassContext& pass) noexcept {
            pass.Commands().SetTexture(graphics::ShaderStage::Pixel, texture, pass.Texture(source));
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return target;
}

Result<GraphTexture> AddDepthToColorCopyPass(RenderGraph& graph, PipelineCache& cache,
                                             ShaderSet& shaders, const MsaaResolveShaders& opened,
                                             GraphTexture source, IntVec2 size,
                                             const char* name) noexcept {
    const char* problem = nullptr;
    if (size.x <= 0 || size.y <= 0) {
        problem = "the source size is empty";
    } else if (source.IsNull()) {
        problem = "the source texture is missing";
    } else if (opened.copyDepthToColorPixel == NoShaderSetEntry) {
        problem = "the depth copy shader is not opened";
    }

    if (problem != nullptr) {
        Log::Error(LogRenderer, "Renderer depth copy pass rejected: {Problem}",
                   StringView(problem));
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.copyDepthToColorPixel,
                                             graphics::PixelFormat::R32Float);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    auto slot = MsaaTextureSlot(shaders, opened.copyDepthToColorPixel, CopyDepthSourceName);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer depth copy shader has no {Texture} texture",
                   StringView(CopyDepthSourceName));
        return Result<GraphTexture>::Failure(slot.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(size.x);
    desc.height = static_cast<uint32>(size.y);
    desc.format = graphics::PixelFormat::R32Float;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto target = graph.CreateTexture(desc, name);
    if (!target) {
        return target;
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(source, graphics::ResourceAccess::SrvGraphics);
    GraphColorTarget color;
    color.texture = target.Value();
    color.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(color);
    const uint32 texture = slot.Value();
    auto added = graph.AddFullscreenPass(
        DepthToColorCopyPassName, GraphPassFlags::None, accesses, cache, request.Value(),
        [=](GraphPassContext& pass) noexcept {
            pass.Commands().SetTexture(graphics::ShaderStage::Pixel, texture, pass.Texture(source));
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return target;
}

Result<GraphTexture> AddDepthCopyPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                      const MsaaResolveShaders& opened, GraphTexture source,
                                      const graphics::TextureDesc& desc,
                                      const char* name) noexcept {
    const char* problem = nullptr;
    if (desc.width == 0 || desc.height == 0) {
        problem = "the target size is empty";
    } else if (source.IsNull()) {
        problem = "the source texture is missing";
    } else if (opened.copyDepthPixel == NoShaderSetEntry) {
        problem = "the depth copy shader is not opened";
    }

    if (problem != nullptr) {
        Log::Error(LogRenderer, "Renderer depth copy pass rejected: {Problem}",
                   StringView(problem));
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto request =
        FullscreenPipelineRequest(shaders, opened.copyDepthPixel, graphics::PixelFormat::R32Float);
    if (!request) {
        return Result<GraphTexture>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    SetDepthOnlyState(pipeline, desc.format);
    auto slot = MsaaTextureSlot(shaders, opened.copyDepthPixel, CopyDepthSourceName);
    if (!slot) {
        Log::Error(LogRenderer, "Renderer depth copy shader has no {Texture} texture",
                   StringView(CopyDepthSourceName));
        return Result<GraphTexture>::Failure(slot.Error());
    }

    auto target = graph.CreateTexture(desc, name);
    if (!target) {
        return target;
    }

    GraphPassAccesses accesses(graph);
    accesses.Texture(source, graphics::ResourceAccess::SrvGraphics);
    GraphDepthTarget depth;
    depth.texture = target.Value();
    depth.depthLoad = GraphLoadAction::Clear;
    depth.stencilLoad = GraphLoadAction::Clear;
    accesses.DepthTarget(depth);
    const uint32 texture = slot.Value();
    auto added = graph.AddFullscreenPass(
        DepthCopyPassName, GraphPassFlags::None, accesses, cache, pipeline,
        [=](GraphPassContext& pass) noexcept {
            pass.Commands().SetTexture(graphics::ShaderStage::Pixel, texture, pass.Texture(source));
        });
    if (!added) {
        return Result<GraphTexture>::Failure(added.Error());
    }

    return target;
}

} // namespace rocks::render
