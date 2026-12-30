#include <Renderer/FrameGeneration.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/ViewDisplayOutput.h>
#include <Renderer/OpticalFlow.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <TraceCapture/TraceCounter.h>

// 창 하나의 프레임 생성이다(Docs/Design/Renderer 57.7절 FG4).
namespace rocks::render {

namespace {

// scRGB에서 1.0이 나타내는 휘도(nit)다.
constexpr float ScRgbUnitNits = 80.0f;
// 화면이 최대 휘도를 알리지 않을 때 쓰는 값(nit)이다.
constexpr float DefaultPeakNits = 1000.0f;

// 순서는 FrameGenerationSkipReason이다.
constexpr const char* SkipReasonNames[] = {"None",          "Disabled",        "NoScene",
                                           "MultipleViews", "UnsupportedView", "TooSmall",
                                           "HistoryReset",  "NoHistory"};
static_assert(sizeof(SkipReasonNames) / sizeof(SkipReasonNames[0]) ==
              static_cast<usize>(FrameGenerationSkipReason::Count));

TraceCounter GeneratedFramesCounter{"frame_generation.generated", TraceCounterKind::Integer};
TraceCounter SkippedFramesCounter{"frame_generation.skipped", TraceCounterKind::Integer};
TraceCounter PacingErrorCounter{"frame_generation.pacing_error_ms", TraceCounterKind::Float};
TraceCounter InputToPresentCounter{"frame_generation.input_to_present_ms", TraceCounterKind::Float};
TraceCounter InputToDisplayCounter{"frame_generation.input_to_display_ms", TraceCounterKind::Float};

double MillisecondsOf(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1.0e-6;
}

float PositiveOr(float value, float fallback) noexcept {
    return math::IsFinite(value) && value > 0.0f ? value : fallback;
}

bool IsInsideWindow(const RenderView& view, IntVec2 windowSize) noexcept {
    const IntVec2 end = view.outputRectMin + view.outputSize;
    return view.outputRectMin.x >= 0 && view.outputRectMin.y >= 0 && view.outputSize.x > 0 &&
           view.outputSize.y > 0 && end.x <= windowSize.x && end.y <= windowSize.y;
}

bool IsPerspective(const RenderView& view) noexcept {
    return view.projection == ViewProjection::Perspective && view.nearPlane > 0.0 &&
           view.tanHalfFov[0] > 0.0 && view.tanHalfFov[1] > 0.0;
}

FrameInterpolationInputs MakeInterpolationInputs(const FrameGenerationInputs& inputs,
                                                 const RendererSceneOutput& output,
                                                 const RenderViewResult& result) noexcept {
    const RenderView& view = result.view;
    FrameInterpolationInputs out;
    out.sceneColor = inputs.sceneLayer;
    out.sceneColorFormat = inputs.sceneLayerFormat;
    out.windowSize = inputs.windowSize;
    out.sceneRectMin = view.outputRectMin;
    out.sceneRectSize = view.outputSize;
    out.depth = output.depth;
    out.velocity = output.velocity;
    out.viewRectMin = view.viewRectMin;
    out.renderSize = view.renderSize;
    out.clipToPrevClip = result.clipToPrevClip;
    out.nearPlane = static_cast<float>(view.nearPlane);
    out.tanHalfFov =
        Vec2(static_cast<float>(view.tanHalfFov[0]), static_cast<float>(view.tanHalfFov[1]));
    if (inputs.colorSpace != graphics::SwapChainColorSpace::Srgb) {
        out.transferFunction = OpticalFlowTransferScRgb;
        out.luminance = FrameGenerationLuminance(view.displayOutput.peakNits,
                                                 view.displayOutput.paperWhiteNits);
    }

    out.lensDistortionLut = output.lensDistortionLut;
    out.reset = result.historyReset;
    out.view = inputs.settings.view;
    out.engineShaders = inputs.engineShaders;
    return out;
}

} // namespace

const char* FrameGenerationSkipReasonName(FrameGenerationSkipReason reason) noexcept {
    return reason < FrameGenerationSkipReason::Count ? SkipReasonNames[static_cast<usize>(reason)]
                                                     : "Unknown";
}

const char* FrameGenerationSupportName(FrameGenerationSupport support) noexcept {
    switch (support) {
    case FrameGenerationSupport::Supported:
        return "Supported";
    case FrameGenerationSupport::NoPresentQueue:
        return "NoPresentQueue";
    case FrameGenerationSupport::UnsupportedDevice:
        return "UnsupportedDevice";
    case FrameGenerationSupport::MissingShaders:
        return "MissingShaders";
    }

    return "Unknown";
}

FrameGenerationSkipReason EvaluateFrameGeneration(const FrameGenerationFacts& facts) noexcept {
    if (!facts.enabled) {
        return FrameGenerationSkipReason::Disabled;
    }

    if (facts.displayedViews == 0) {
        return FrameGenerationSkipReason::NoScene;
    }

    if (facts.displayedViews > 1) {
        return FrameGenerationSkipReason::MultipleViews;
    }

    if (!facts.supportedView) {
        return FrameGenerationSkipReason::UnsupportedView;
    }

    if (!MakeFrameInterpolationPlan(facts.renderSize, facts.windowSize)) {
        return FrameGenerationSkipReason::TooSmall;
    }

    return facts.historyReset ? FrameGenerationSkipReason::HistoryReset
                              : FrameGenerationSkipReason::None;
}

Vec2 FrameGenerationLuminance(float peakNits, float paperWhiteNits) noexcept {
    const float peak = PositiveOr(peakNits, DefaultPeakNits);
    const float paperWhite = PositiveOr(paperWhiteNits, ViewDisplayOutput{}.paperWhiteNits);
    return Vec2(0.0f, peak * ScRgbUnitNits / paperWhite);
}

FrameGeneration::FrameGeneration(Allocator& allocator) noexcept
    : interpolation_(allocator), history_(allocator) {
}

FrameGenerationSupport FrameGeneration::QueryCaps(const graphics::DeviceCaps& caps,
                                                  const ShaderSet& engineShaders) noexcept {
    if (!caps.features.pacedPresent) {
        return FrameGenerationSupport::NoPresentQueue;
    }

    if (!OpticalFlow::IsDeviceSupported(caps)) {
        return FrameGenerationSupport::UnsupportedDevice;
    }

    return FrameInterpolation::IsSupported(caps, engineShaders)
               ? FrameGenerationSupport::Supported
               : FrameGenerationSupport::MissingShaders;
}

graphics::SwapChainPresentMode
FrameGeneration::SelectPresentMode(const graphics::DeviceCaps& caps, const ShaderSet& engineShaders,
                                   const FrameGenerationSettings& settings) noexcept {
    if (shaderEpoch_ != engineShaders.Epoch() || settings.method == FrameGenerationMethod::None) {
        shaderEpoch_ = engineShaders.Epoch();
        failures_ = 0;
        warnedSupport_ = FrameGenerationSupport::Supported;
        multipleViewsWarned_ = false;
    }

    if (settings.method == FrameGenerationMethod::None || failures_ >= FailureLimit) {
        return graphics::SwapChainPresentMode::Direct;
    }

    const FrameGenerationSupport support = QueryCaps(caps, engineShaders);
    if (support == FrameGenerationSupport::Supported) {
        return graphics::SwapChainPresentMode::Paced;
    }

    if (warnedSupport_ != support) {
        warnedSupport_ = support;
        Log::Warning(LogRenderer, "Frame generation is not available: {Reason}",
                     FrameGenerationSupportName(support));
    }

    return graphics::SwapChainPresentMode::Direct;
}

FrameGeneration::DisplayedView
FrameGeneration::FindDisplayedView(const FrameGenerationInputs& inputs) noexcept {
    DisplayedView displayed;
    for (const RendererSceneOutput& output : inputs.sceneOutputs) {
        if (output.displayed) {
            displayed.output = &output;
            ++displayed.count;
        }
    }

    if (displayed.count != 1) {
        return displayed;
    }

    for (const RenderViewResult& view : inputs.views) {
        if (!view.reflectionCapture && view.view.id == displayed.output->view) {
            displayed.view = &view;
            break;
        }
    }

    return displayed;
}

FrameGenerationFacts FrameGeneration::MakeFacts(const FrameGenerationInputs& inputs,
                                                const DisplayedView& displayed) noexcept {
    FrameGenerationFacts facts;
    facts.enabled = inputs.settings.method != FrameGenerationMethod::None &&
                    inputs.presentMode == graphics::SwapChainPresentMode::Paced;
    facts.displayedViews = displayed.count;
    facts.windowSize = inputs.windowSize;
    if (displayed.view != nullptr) {
        const RenderView& view = displayed.view->view;
        facts.supportedView = IsPerspective(view) && IsInsideWindow(view, inputs.windowSize) &&
                              !displayed.output->depth.IsNull();
        facts.renderSize = view.renderSize;
        facts.historyReset = displayed.view->historyReset;
    }

    return facts;
}

Result<FrameGenerationResult>
FrameGeneration::AddPasses(RenderGraph& graph, PipelineCache& cache,
                           const FrameGenerationInputs& inputs) noexcept {
    using ResultType = Result<FrameGenerationResult>;
    framePending_ = false;
    frameGenerated_ = false;
    const DisplayedView displayed = FindDisplayedView(inputs);
    const FrameGenerationSkipReason reason = EvaluateFrameGeneration(MakeFacts(inputs, displayed));
    if (reason == FrameGenerationSkipReason::MultipleViews && !multipleViewsWarned_) {
        multipleViewsWarned_ = true;
        Log::Warning(LogRenderer,
                     "Frame generation needs one scene view in the window (got {Views}); only "
                     "rendered frames are shown",
                     displayed.count);
    }

    if (reason != FrameGenerationSkipReason::None &&
        reason != FrameGenerationSkipReason::HistoryReset) {
        history_.Release();
        return ResultType::Success(Skip(reason));
    }

    framePending_ = true;
    auto interpolated = interpolation_.AddPasses(
        graph, cache, history_,
        MakeInterpolationInputs(inputs, *displayed.output, *displayed.view));
    if (!interpolated) {
        FinishFrame(false);
        return ResultType::Failure(interpolated.Error());
    }

    if (interpolated.Value().color.IsNull()) {
        return ResultType::Success(Skip(reason == FrameGenerationSkipReason::HistoryReset
                                            ? reason
                                            : FrameGenerationSkipReason::NoHistory));
    }

    frameGenerated_ = true;
    ++statistics_.generated;
    GeneratedFramesCounter.Add(1);
    FrameGenerationResult result;
    result.color = interpolated.Value().color;
    result.reason = FrameGenerationSkipReason::None;
    return ResultType::Success(result);
}

FrameGenerationResult FrameGeneration::Skip(FrameGenerationSkipReason reason) noexcept {
    if (reason != FrameGenerationSkipReason::Disabled) {
        ++statistics_.skipped[static_cast<usize>(reason)];
        SkippedFramesCounter.Add(1);
    }

    FrameGenerationResult result;
    result.reason = reason;
    return result;
}

void FrameGeneration::FinishFrame(bool executed) noexcept {
    if (!framePending_) {
        return;
    }

    framePending_ = false;
    if (executed) {
        // 이력만 쌓은 프레임의 성공은 세지 않는다. 보간 pass만 실패하면 실패와 그런 프레임이
        // 번갈아 나오므로, 여기서 되돌리면 멈추지 못한다.
        if (frameGenerated_) {
            failures_ = 0;
        }

        return;
    }

    history_.Release();
    ++failures_;
    if (failures_ == FailureLimit) {
        Log::Warning(LogRenderer,
                     "Frame generation stops after {Failures} failures without a generated frame; "
                     "turn it off "
                     "and on to try again",
                     failures_);
    }
}

void FrameGeneration::ReleaseHistory() noexcept {
    framePending_ = false;
    history_.Release();
}

void FrameGeneration::Close() noexcept {
    ReleaseHistory();
    interpolation_.Reset();
}

void FrameGeneration::TakeRetiredHandles(Array<RenderHandle>& retired) noexcept {
    history_.TakeRetiredHandles(retired);
}

void TraceWindowPresentStatistics(const graphics::PresentStatistics& statistics) noexcept {
    PacingErrorCounter.SetFloat(MillisecondsOf(statistics.pacingError));
    InputToPresentCounter.SetFloat(MillisecondsOf(statistics.inputToPresent));
    InputToDisplayCounter.SetFloat(MillisecondsOf(statistics.inputToDisplay));
}

} // namespace rocks::render
