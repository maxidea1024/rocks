#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Graphics/ShaderBindings.h>
#include <RenderBase/EngineShaderHost.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/TerrainTargetDrawing.h>

#include "MipTransition.h"

namespace rocks::render {

namespace {

inline constexpr LogCategory LogTerrainTarget{"RenderBase.TerrainTarget"};

// 그리기 하나가 묶을 것이다.
struct TerrainTargetPipeline {
    graphics::PipelineHandle pipeline;
    uint32 slots[TerrainTargetSourceCount] = {};
    uint32 slotCount = 0;
};

Result<TerrainTargetPipeline> PrepareTerrainTarget(ShaderSet& set, PipelineCache& cache,
                                                   const TerrainTargetDrawing& drawing) noexcept {
    using Out = Result<TerrainTargetPipeline>;
    auto entry = set.FindEntry(drawing.isWeight ? TerrainTargetWeightPixelType.hash
                                                : TerrainTargetHeightPixelType.hash);
    if (!entry) {
        return Out::Failure(entry.Error());
    }

    const shader::ShaderBindingLayout* layout = set.BindingLayout(entry.Value());
    if (layout == nullptr) {
        return Out::Failure(ErrorCode::NotFound);
    }

    TerrainTargetPipeline out;
    out.slotCount = drawing.isWeight ? TerrainTargetSourceCount : 1u;
    for (uint32 index = 0; index < out.slotCount; ++index) {
        auto slot = graphics::FindTextureSlot(*layout, TerrainTargetSourceNames[index]);
        if (!slot) {
            return Out::Failure(slot.Error());
        }

        out.slots[index] = slot.Value();
    }

    auto request = FullscreenPipelineRequest(set, entry.Value(), drawing.desc.format);
    if (!request) {
        return Out::Failure(request.Error());
    }

    request.Value().state.drawConstantBytes = sizeof(TerrainTargetConstants);
    auto pipeline = cache.FindOrCreate(request.Value());
    if (!pipeline) {
        return Out::Failure(pipeline.Error());
    }

    out.pipeline = pipeline.Value();
    return Out::Success(out);
}

// draw가 읽는 장치 텍스처다. 읽지 않는 칸에는 읽는 것 가운데 하나를 넣는다(셰이더의 모든 자리가
// 묶여 있어야 한다). 하나라도 없으면 그 오류다.
Result<void>
FindTerrainTargetSources(const RenderLaneContext& context, const TerrainTargetDraw& draw,
                         uint32 count,
                         graphics::TextureHandle (&out)[TerrainTargetSourceCount]) noexcept {
    graphics::TextureHandle any;
    for (uint32 index = 0; index < count; ++index) {
        out[index] = {};
        if (draw.sources[index].IsNull()) {
            continue;
        }

        auto texture = context.Handles().Texture(draw.sources[index]);
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        out[index] = texture.Value();
        any = texture.Value();
    }

    if (any.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 index = 0; index < count; ++index) {
        if (out[index].IsNull()) {
            out[index] = any;
        }
    }

    return Result<void>::Success();
}

Result<void> RecordTerrainTargetDraw(graphics::CommandContext& commands,
                                     const TerrainTargetPipeline& pipeline,
                                     const TerrainTargetDraw& draw,
                                     Span<const graphics::TextureHandle> sources) noexcept {
    commands.SetPipeline(pipeline.pipeline);
    commands.SetScissor(draw.scissor);
    for (uint32 index = 0; index < pipeline.slotCount; ++index) {
        commands.SetTexture(graphics::ShaderStage::Pixel, pipeline.slots[index], sources[index]);
    }

    if (auto bound = commands.SetDrawConstants(graphics::DrawConstantBytes(draw.constants));
        !bound) {
        return bound;
    }

    DrawFullscreenTriangle(commands);
    return Result<void>::Success();
}

// 층마다 지우고 그린다. 실패하면 그 뒤의 층은 건드리지 않는다.
Result<void> RecordTerrainTargetSlices(RenderLaneContext& context, graphics::TextureHandle target,
                                       const TerrainTargetDrawing& drawing,
                                       const TerrainTargetPipeline& pipeline) noexcept {
    graphics::Device& device = context.Device();
    graphics::TextureHandle sources[TerrainTargetSourceCount];
    usize next = 0;
    for (uint32 slice = 0; slice < drawing.slices.Size(); ++slice) {
        graphics::PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target;
        pass.colors[0].load = graphics::LoadAction::Clear;
        pass.colors[0].clear = drawing.slices[slice];
        pass.colors[0].slice = slice;
        auto commands = device.BeginPass(pass);
        if (!commands) {
            return Result<void>::Failure(commands.Error());
        }

        Result<void> drawn = Result<void>::Success();
        for (; next < drawing.draws.Size() && drawing.draws[next].slice == slice; ++next) {
            const TerrainTargetDraw& draw = drawing.draws[next];
            if (drawn) {
                drawn = FindTerrainTargetSources(context, draw, pipeline.slotCount, sources);
            }

            if (drawn) {
                drawn = RecordTerrainTargetDraw(
                    *commands.Value(), pipeline, draw,
                    Span<const graphics::TextureHandle>(sources, pipeline.slotCount));
            }
        }

        auto ended = device.EndFrame();
        if (!drawn) {
            return drawn;
        }

        if (!ended) {
            return Result<void>::Failure(ended.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> DrawTerrainTarget(RenderLaneContext& context, EngineRenderResources* resources,
                               graphics::TextureHandle target,
                               const TerrainTargetDrawing& drawing) noexcept {
    if (resources == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto pipelines = resources->UtilityPipelines();
    if (!pipelines) {
        return Result<void>::Failure(pipelines.Error());
    }

    auto pipeline = PrepareTerrainTarget(*resources->Shaders(), *pipelines.Value(), drawing);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    // 지우기 전에 모두 본다. 지운 뒤에 빠진 것을 알면 구멍 난 그림이 남는다.
    graphics::TextureHandle sources[TerrainTargetSourceCount];
    const uint32 slotCount = pipeline.Value().slotCount;
    for (const TerrainTargetDraw& draw : drawing.draws) {
        if (auto found = FindTerrainTargetSources(context, draw, slotCount, sources); !found) {
            return found;
        }
    }

    auto recorded = RecordTerrainTargetSlices(context, target, drawing, pipeline.Value());
    // 도중에 실패해도 머티리얼이 읽는 텍스처다.
    auto readable = MakeMipReadable(context.Device(), target, 0);
    if (!recorded) {
        return recorded;
    }

    return readable;
}

} // namespace

void DrawTerrainTargetOnLane(RenderLaneContext& context, TerrainTargetDrawing& drawing) noexcept {
    auto target = context.Handles().Texture(drawing.target);
    if (!target) {
        return;
    }

    RenderLaneProcessor* processor = context.Processor();
    EngineRenderResources* resources =
        processor != nullptr ? processor->EngineResources() : nullptr;
    auto drawn = DrawTerrainTarget(context, resources, target.Value(), drawing);
    // 자원이 없으면 지난 실패를 적을 곳도 없다.
    const bool isNews =
        resources == nullptr ||
        resources->NoteUtilityResult(EngineUtilityWork::TerrainTarget, drawing.target,
                                     drawn ? ErrorCode::None : drawn.Error());
    if (isNews && !drawn) {
        Log::Error(LogTerrainTarget,
                   "Terrain {Kind} could not be drawn to a {Format} render target: {Error}",
                   drawing.isWeight ? StringView("weights") : StringView("heights"),
                   graphics::PixelFormatName(drawing.desc.format), ErrorCodeName(drawn.Error()));
    }
}

} // namespace rocks::render
