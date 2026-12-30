#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>

// TemporalAA 자리 외부 업스케일러의 등록·고르기·history 수명이다(Docs/Design/Renderer 50.5절 UP1).
namespace rocks::render {

Result<void>
RendererGpu::SetTemporalUpscalerAdapter(const graphics::DeviceCaps& caps,
                                        UniquePtr<TemporalUpscalerAdapter> adapter) noexcept {
    if (adapter == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TemporalUpscalerMethod method = adapter->Method();
    const uint32 index = static_cast<uint32>(method);
    if (method == TemporalUpscalerMethod::Builtin || index >= TemporalUpscalerMethodCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (temporalUpscalers_[index] != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyRegistered);
    }

    const UpscalerCaps upscalerCaps = adapter->QueryCaps(caps);
    if (upscalerCaps.supported && upscalerCaps.kind != UpscalerKind::Temporal) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TemporalUpscalerAvailabilityEntry& entry = temporalUpscalerAvailability_.methods[index];
    entry.registered = true;
    entry.supported = upscalerCaps.supported;
    entry.minFraction = upscalerCaps.minFraction;
    entry.maxFraction = upscalerCaps.maxFraction;
    entry.propagatesAlpha = upscalerCaps.propagatesAlpha;
    entry.orthographic = upscalerCaps.orthographic;
    entry.needsPreTranslucencyColor = upscalerCaps.needsPreTranslucencyColor;
    entry.composesSeparateTranslucency = upscalerCaps.composesSeparateTranslucency;
    entry.distortsLens = upscalerCaps.distortsLens;
    entry.version = upscalerCaps.version;
    temporalUpscalers_[index] = Move(adapter);
    Log::Info(LogRenderer,
              "Temporal upscaler {Upscaler} {Major}.{Minor}.{Patch} registered (supported "
              "{Supported}, fraction {Min} to {Max})",
              TemporalUpscalerMethodName(method), entry.version.major, entry.version.minor,
              entry.version.patch, entry.supported, entry.minFraction, entry.maxFraction);
    return Result<void>::Success();
}

TemporalUpscalerMethod RendererGpu::LatestTemporalUpscaler(RenderSceneId scene,
                                                           ViewId view) const noexcept {
    if (const SceneBuffers* buffers = FindScene(scene)) {
        return buffers->temporalUpscalerViews.MethodOf(view);
    }

    return TemporalUpscalerMethod::Builtin;
}

void RendererGpu::RetireTemporalUpscalerView(RenderSceneId scene, ViewId view,
                                             TemporalUpscalerMethod method) noexcept {
    const uint32 index = static_cast<uint32>(method);
    if (method == TemporalUpscalerMethod::Builtin || index >= TemporalUpscalerMethodCount ||
        temporalUpscalers_[index] == nullptr) {
        return;
    }

    temporalUpscalers_[index]->RetireSceneView(scene, view);
}

void RendererGpu::TakeTemporalUpscalerHandles(Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<TemporalUpscalerAdapter>& adapter : temporalUpscalers_) {
        if (adapter != nullptr) {
            adapter->TakeRetiredHandles(retired);
        }
    }
}

void RendererGpu::UpdateTemporalUpscalerViews(SceneBuffers& buffers,
                                              Span<const RenderViewResult> frameViews) noexcept {
    TemporalUpscalerViewStates& states = buffers.temporalUpscalerViews;
    states.BeginFrame();
    for (const RenderViewResult& view : frameViews) {
        // TAA가 아닌 view는 내장(어댑터 history가 있었으면 놓는다).
        TemporalUpscalerMethod requested = TemporalUpscalerMethod::Builtin;
        TemporalUpscalerResolution resolution;
        if (view.view.temporalAA && view.view.outputSize.x > 0) {
            requested = WantedTemporalUpscaler(view.view.post);
            const float fraction = static_cast<float>(view.view.renderSize.x) /
                                   static_cast<float>(view.view.outputSize.x);
            resolution =
                ResolveTemporalUpscaler(view.view.post, temporalUpscalerAvailability_, fraction,
                                        view.view.projection == ViewProjection::Orthographic);
        }

        auto updated = states.Update(view.view.id, requested, resolution);
        if (!updated) {
            // 같은 view가 두 번 오거나 목록이 자라지 못했다 — 이 view는 지난 상태 그대로 내장이
            // 아닐 수 있으니 알린다.
            Log::Error(LogRenderer,
                       "Temporal upscaler state of view {Index} could not be updated: {Error}",
                       view.view.id.slot.index, ErrorCodeName(updated.Error()));
            continue;
        }

        if (updated.Value().warn) {
            Log::Warning(LogRenderer,
                         "Temporal upscaler {Upscaler} is unavailable for view {Index} ({Reason}); "
                         "the view uses {Used}",
                         TemporalUpscalerMethodName(requested), view.view.id.slot.index,
                         TemporalUpscalerUnavailableReasonName(resolution.reason),
                         resolution.method == TemporalUpscalerMethod::Builtin
                             ? "the built-in temporal AA"
                             : TemporalUpscalerMethodName(resolution.method));
        }

        if (updated.Value().retire) {
            RetireTemporalUpscalerView(buffers.scene, view.view.id, updated.Value().retireMethod);
        }
    }

    if (auto ended = states.EndFrame(temporalUpscalerRetired_); !ended) {
        Log::Error(LogRenderer,
                   "Temporal upscaler views that left the frame could not all be listed for "
                   "release: {Error}",
                   ErrorCodeName(ended.Error()));
    }

    for (const TemporalUpscalerViewRetire& gone : temporalUpscalerRetired_) {
        RetireTemporalUpscalerView(buffers.scene, gone.view, gone.method);
    }

    temporalUpscalerRetired_.Clear();
}

} // namespace rocks::render
