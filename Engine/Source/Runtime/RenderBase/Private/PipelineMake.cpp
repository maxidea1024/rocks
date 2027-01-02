#include "PipelineMake.h"

#include <Core/Diagnostics/Log.h>
#include <Platform/Clock.h>
#include <RenderBase/ComputePipelineState.h>
#include <RenderBase/PipelineCreationLog.h>
#include <RenderBase/PipelineCreationTimer.h>

namespace rocks::render {

namespace pipeline_make_detail {

constexpr LogCategory LogPipelineMake{"Pipeline"};
constexpr StringView ShaderFailed = "a shader of the pipeline could not be created";

Result<graphics::PipelineHandle> Create(graphics::Device& device, const PipelineWork& work,
                                        graphics::PipelineCompileContext& context,
                                        bool& shaderFailed) noexcept {
    using Outcome = Result<graphics::PipelineHandle>;
    shaderFailed = true;
    auto first = work.Set().DeviceShader(work.Entry(), &context);
    if (!first) {
        return Outcome::Failure(first.Error());
    }

    if (work.compute != nullptr) {
        shaderFailed = false;
        graphics::ComputePipelineDesc desc;
        if (auto filled = FillComputeState(*work.Set().BindingLayout(work.Entry()), desc);
            !filled) {
            return Outcome::Failure(filled.Error());
        }

        desc.computeShader = first.Value();
        desc.compile = &context;
        return device.CreateComputePipeline(desc);
    }

    auto pixel = work.PixelSet().DeviceShader(work.PixelEntry(), &context);
    if (!pixel) {
        return Outcome::Failure(pixel.Error());
    }

    shaderFailed = false;
    graphics::PipelineDesc desc = work.graphics->state;
    desc.vertexShader = first.Value();
    desc.pixelShader = pixel.Value();
    desc.compile = &context;
    return device.CreatePipeline(desc);
}

} // namespace pipeline_make_detail

PipelineMakeResult::~PipelineMakeResult() noexcept {
    namespace detail = pipeline_make_detail;
    if (log != nullptr) {
        log->Add(record);
    }

    if (!reportsFailure || pipeline || pipeline.Error() == ErrorCode::Destroyed) {
        return;
    }

    if (pipeline.Error() == ErrorCode::OutOfMemory) {
        Log::Warning(detail::LogPipelineMake,
                     "There was no memory to prewarm the pipeline {First} {Second}; it is created "
                     "when it is requested again or drawn",
                     StringView(record.shaders[0]), StringView(record.shaders[1]));
        return;
    }

    Log::Error(detail::LogPipelineMake,
               "The pipeline {First} {Second} could not be prewarmed: {Error} ({Reason})",
               StringView(record.shaders[0]), StringView(record.shaders[1]),
               ErrorCodeName(pipeline.Error()), text.View());
}

Result<void> CheckPipelineSets(const ShaderSet& set, const ShaderSet& pixelSet) noexcept {
    const ShaderSetState state = set.State();
    const ShaderSetState pixelState = &pixelSet != &set ? pixelSet.State() : state;
    if (state == ShaderSetState::Retired || pixelState == ShaderSetState::Retired) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    return state == ShaderSetState::Ready && pixelState == ShaderSetState::Ready
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::NotReady);
}

void MakePipeline(graphics::Device& device, const PipelineWork& work,
                  graphics::PipelineCompileContext& context, PipelineMakeResult& made) noexcept {
    namespace detail = pipeline_make_detail;
    ShaderSet& set = work.Set();
    ShaderSet& pixelSet = work.PixelSet();
    made.log = set.PipelineLog();
    PipelineCreationTimer::Describe(set, work.Entry(),
                                    work.graphics != nullptr ? &pixelSet : nullptr,
                                    work.PixelEntry(), made.record);
    const uint64 started = made.log != nullptr ? platform::MonotonicNanoseconds() : 0;
    bool shaderFailed = false;
    made.pipeline = detail::Create(device, work, context, shaderFailed);
    made.record.driverNanoseconds =
        made.log != nullptr ? platform::MonotonicNanoseconds() - started : 0;
    made.record.created = made.pipeline.IsOk();
    if (made.pipeline) {
        return;
    }

    if (!CheckPipelineSets(set, pixelSet)) {
        made.pipeline = Result<graphics::PipelineHandle>::Failure(ErrorCode::Destroyed);
        made.log = nullptr;
        return;
    }

    const StringView reason(context.error);
    if (!reason.IsEmpty()) {
        made.text.Assign(reason);
    } else {
        made.text.Assign(shaderFailed ? detail::ShaderFailed
                                      : StringView(ErrorCodeName(made.pipeline.Error())));
    }
}

} // namespace rocks::render
