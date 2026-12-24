#include <Renderer/RoughRefractionGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/DeviceCaps.h>
#include <Graphics/DeviceTypes.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RoughRefraction.h>
#include <RendererShaders/RoughRefractionShaderParameters.h>
#include <RendererShaders/RoughRefractionShaderParameters.shaderparams.h>
#include <RendererShaders/RoughRefractionShaderTypes.h>

#include "ComputeParametersPass.h"
#include "PostPassHelpers.h"

// 거친 굴절의 배경 밉 pass다(Docs/Design/Renderer 53.10절 FU10).
namespace rocks::render {

namespace {

TraceScopeName RoughRefractionCopyPassName("Renderer.RoughRefractionCopy");
TraceScopeName RoughRefractionDownsamplePassName("Renderer.RoughRefractionDownsample");
TraceScopeName RoughRefractionBlurPassName("Renderer.RoughRefractionBlur");

graphics::PipelineBindingNames RoughRefractionCopyBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "roughRefractionCopyTarget";
    return names;
}

graphics::PipelineBindingNames RoughRefractionFilterBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = "roughRefractionFilterTarget";
    return names;
}

IntVec2 RoughRefractionMipSize(const IntVec2& size, uint32 mip) noexcept {
    return IntVec2(math::Max(size.x >> mip, 1), math::Max(size.y >> mip, 1));
}

// 필터 pass마다 같은 것이다.
struct RoughRefractionFilterContext {
    RenderGraph& graph;
    const graphics::Device& device;
    PipelineCache& cache;
    ShaderSet& shaders;
    const PostShaderPass& pass;
};

struct RoughRefractionFilterStep {
    GraphTexture source;
    uint32 sourceMip = 0;
    GraphTexture target;
    uint32 targetMip = 0;
    RoughRefractionFilterConstants constants{};
    TraceScopeName* name = nullptr;
};

Result<void> AddRoughRefractionFilter(const RoughRefractionFilterContext& context,
                                      const RoughRefractionFilterStep& step) noexcept {
    auto read = post_pass::CreateMipView(context.graph, step.source, step.sourceMip,
                                         graphics::ViewAccess::Read);
    auto write = post_pass::CreateMipView(context.graph, step.target, step.targetMip,
                                          graphics::ViewAccess::ReadWrite);
    auto* parameters = context.graph.AllocateParameters<RoughRefractionFilterParameters>();
    if (!read || !write || parameters == nullptr) {
        return Result<void>::Failure(!read    ? read.Error()
                                     : !write ? write.Error()
                                              : ErrorCode::OutOfMemory);
    }

    parameters->roughRefractionFilterInput.view = read.Value();
    parameters->roughRefractionFilterInput.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    parameters->roughRefractionFilterTarget.view = write.Value();
    graphics::TextureViewDesc readDesc;
    readDesc.firstMip = step.sourceMip;
    readDesc.mipCount = 1;
    RoughRefractionFilterConstants constants = step.constants;
    constants.filterInput = {
        static_cast<float>(graphics::TextureViewBaseMip(context.device.Caps().features, readDesc)),
        0.0f, 0.0f, 0.0f};
    return AddComputeParametersPass(
        context.graph, context.cache, context.shaders, context.pass.entry, *context.pass.map,
        RoughRefractionFilterBindingNames(), parameters, &constants,
        post_pass::GroupsOf(IntVec2(constants.filterSize.x, constants.filterSize.y)), *step.name,
        "rough refraction filter");
}

Result<void> AddRoughRefractionCopy(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const PostShaderPass& pass,
                                    const RoughRefractionBackgroundInputs& inputs,
                                    GraphTexture background) noexcept {
    auto write = post_pass::CreateMipView(graph, background, 0, graphics::ViewAccess::ReadWrite);
    auto* parameters = graph.AllocateParameters<RoughRefractionCopyParameters>();
    if (!write || parameters == nullptr) {
        return Result<void>::Failure(!write ? write.Error() : ErrorCode::OutOfMemory);
    }

    parameters->roughRefractionColor.texture = inputs.color;
    parameters->roughRefractionDepth.texture = inputs.depth;
    parameters->roughRefractionCopyTarget.view = write.Value();
    RoughRefractionCopyConstants constants{};
    constants.copyClipToView = ToShaderMatrix(inputs.clipToView);
    constants.copyRectMins = {inputs.colorRectMin.x, inputs.colorRectMin.y, inputs.depthRectMin.x,
                              inputs.depthRectMin.y};
    constants.copySize = {inputs.renderSize.x, inputs.renderSize.y, 0, 0};
    constants.copyLimits = {inputs.maxLuminance, 0.0f, 0.0f, 0.0f};
    return AddComputeParametersPass(graph, cache, shaders, pass.entry, *pass.map,
                                    RoughRefractionCopyBindingNames(), parameters, &constants,
                                    post_pass::GroupsOf(inputs.renderSize),
                                    RoughRefractionCopyPassName, "rough refraction copy");
}

} // namespace

bool SupportsRoughRefraction(const graphics::Device& device) noexcept {
    constexpr graphics::PixelFormatCaps Needed = graphics::PixelFormatCaps::RenderTarget |
                                                 graphics::PixelFormatCaps::Blendable |
                                                 graphics::PixelFormatCaps::Sampled;
    return device.Caps().features.independentBlend &&
           graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(RoughRefractionVarianceFormat),
                                        Needed) &&
           graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(RoughRefractionDistanceFormat),
                                        Needed);
}

Result<void> OpenRoughRefraction(Allocator& allocator, ShaderSet& shaders,
                                 RoughRefractionShaders& out) noexcept {
    auto copy =
        post_pass::OpenPass(allocator, shaders, RoughRefractionCopyComputeType, 0,
                            shader::ShaderParameterLayoutOf<RoughRefractionCopyParameters>(),
                            RoughRefractionCopyBindingNames());
    auto filter =
        post_pass::OpenPass(allocator, shaders, RoughRefractionFilterComputeType, 0,
                            shader::ShaderParameterLayoutOf<RoughRefractionFilterParameters>(),
                            RoughRefractionFilterBindingNames());
    if (!copy || !filter) {
        const ErrorCode error = !copy ? copy.Error() : filter.Error();
        Log::Error(LogRenderer,
                   "Renderer rough refraction shaders are not usable (recook the engine shaders): "
                   "{Error}",
                   ErrorCodeName(error));
        return Result<void>::Failure(error);
    }

    out.copy = Move(copy.Value());
    out.filter = Move(filter.Value());
    return Result<void>::Success();
}

Result<GraphTexture> AddRoughRefractionBackgroundPasses(
    RenderGraph& graph, const graphics::Device& device, PipelineCache& cache, ShaderSet& shaders,
    const RoughRefractionShaders& opened, const RoughRefractionBackgroundInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    const IntVec2 size = inputs.renderSize;
    if (!opened.IsOpen() || inputs.color.IsNull() || inputs.depth.IsNull() || size.x <= 0 ||
        size.y <= 0 || inputs.mipCount == 0 || !(inputs.maxLuminance > 0.0f)) {
        Log::Error(LogRenderer,
                   "Renderer rough refraction background needs shaders, color, depth, a size "
                   "({Width}x{Height}), mips ({Mips}) and a luminance limit ({Limit})",
                   size.x, size.y, inputs.mipCount, inputs.maxLuminance);
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    auto background =
        post_pass::CreateTexture(graph, size, inputs.mipCount, graphics::PixelFormat::RGBA16Float,
                                 "RoughRefractionBackground");
    if (!background) {
        return background;
    }

    if (auto copied =
            AddRoughRefractionCopy(graph, cache, shaders, opened.copy, inputs, background.Value());
        !copied) {
        return ResultType::Failure(copied.Error());
    }

    // 밉을 모두 만든 뒤 흐린다. 흐린 밉에서 다음 밉을 만들면 흐림이 겹친다.
    const RoughRefractionFilterContext context{graph, device, cache, shaders, opened.filter};
    for (uint32 mip = 1; mip < inputs.mipCount; ++mip) {
        const IntVec2 sourceSize = RoughRefractionMipSize(size, mip - 1);
        const IntVec2 targetSize = RoughRefractionMipSize(size, mip);
        RoughRefractionFilterStep step;
        step.source = background.Value();
        step.sourceMip = mip - 1;
        step.target = background.Value();
        step.targetMip = mip;
        step.constants.filterSize = {targetSize.x, targetSize.y, 1, 0};
        // 윗밉 2 × 2의 가운데다. 폭이 홀수면 마지막 열은 읽지 않는다.
        step.constants.filterScale = {2.0f / static_cast<float>(sourceSize.x),
                                      2.0f / static_cast<float>(sourceSize.y), 0.0f, 0.0f};
        step.constants.filterTaps0 = {0.0f, 1.0f, 0.0f, 0.0f};
        step.name = &RoughRefractionDownsamplePassName;
        if (auto added = AddRoughRefractionFilter(context, step); !added) {
            return ResultType::Failure(added.Error());
        }
    }

    if (inputs.mipCount == 1) {
        return background;
    }

    auto horizontal =
        post_pass::CreateTexture(graph, RoughRefractionMipSize(size, 1), inputs.mipCount - 1,
                                 graphics::PixelFormat::RGBA16Float, "RoughRefractionHorizontal");
    if (!horizontal) {
        return horizontal;
    }

    const RoughRefractionBlurTaps blur = MakeRoughRefractionBlurTaps();
    const auto packed = [&blur](uint32 first) noexcept {
        const Vec2d& a = blur.taps[first];
        const Vec2d& b = blur.taps[first + 1];
        return shader::ShaderFloat4{static_cast<float>(a.x), static_cast<float>(a.y),
                                    static_cast<float>(b.x), static_cast<float>(b.y)};
    };
    for (uint32 mip = 1; mip < inputs.mipCount; ++mip) {
        const IntVec2 mipSize = RoughRefractionMipSize(size, mip);
        const float texelX = 1.0f / static_cast<float>(mipSize.x);
        const float texelY = 1.0f / static_cast<float>(mipSize.y);
        RoughRefractionFilterStep step;
        step.source = background.Value();
        step.sourceMip = mip;
        step.target = horizontal.Value();
        step.targetMip = mip - 1;
        step.constants.filterSize = {mipSize.x, mipSize.y,
                                     static_cast<int32>(RoughRefractionBlurTapCount), 0};
        step.constants.filterScale = {texelX, texelY, texelX, 0.0f};
        step.constants.filterTaps0 = packed(0);
        step.constants.filterTaps1 = packed(2);
        step.constants.filterTaps2 = packed(4);
        step.name = &RoughRefractionBlurPassName;
        if (auto added = AddRoughRefractionFilter(context, step); !added) {
            return ResultType::Failure(added.Error());
        }

        step.source = horizontal.Value();
        step.sourceMip = mip - 1;
        step.target = background.Value();
        step.targetMip = mip;
        step.constants.filterScale = {texelX, texelY, 0.0f, texelY};
        if (auto added = AddRoughRefractionFilter(context, step); !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return background;
}

} // namespace rocks::render
