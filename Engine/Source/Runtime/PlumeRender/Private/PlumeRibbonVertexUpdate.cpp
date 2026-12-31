#include "PlumeRibbonVertexUpdate.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonGenerationInput.h>
#include <Plume/PlumeSystemInstance.h>

#include "PlumeRenderLog.h"

namespace rocks {

Result<void> PlumeRegenerateRibbon(const PlumeRuntimeRibbonRenderer& ribbon,
                                   const ParticleBuffer* particles, uint64 tickSerial,
                                   StringView system, uint32 renderer,
                                   PlumeRibbonRendererState& state) noexcept {
    // 다른 인스턴스(tick 표지 위 32bit — 다시 만든 인스턴스)의 자료면 평활과 경고 표지를 새로
    // 시작한다(UE는 인스턴스를 다시 만들면 렌더러를 새로 만든다 — NC:2350–2357).
    const uint64 previous = state.generatedTickSerial;
    if (previous != 0 && (previous >> 32) != (tickSerial >> 32)) {
        state.smoothing = PlumeRibbonTessellationSmoothing();
        state.generationErrorReported = false;
    }

    state.generatedTickSerial = tickSerial;
    state.hasData = false;
    if (particles == nullptr) {
        state.vertexData.Clear();
        return Result<void>::Success();
    }

    const PlumeRibbonGenerationInput input(*particles, ribbon.layout, ribbon.generation, ribbon.uv0,
                                           ribbon.uv1);
    auto made = PlumeGenerateRibbonVertexData(input, state.vertexData);
    if (!made) {
        state.vertexData.Clear();
        if (made.Error() == ErrorCode::OutOfMemory) {
            // 같은 tick의 다음 build(일시정지 중 포함)가 다시 만든다.
            state.generatedTickSerial = previous;
            return Result<void>::Failure(made.Error());
        }

        if (!state.generationErrorReported) {
            state.generationErrorReported = true;
            Log::Warning(LogPlumeRender,
                         "Plume system {System} ribbon renderer {Renderer} vertex data was not "
                         "generated ({Error}); the ribbon is not drawn",
                         system, renderer, ErrorCodeName(made.Error()));
        }

        return Result<void>::Success();
    }

    state.hasData = made.Value();
    if (state.hasData) {
        PlumeUpdateRibbonTessellationSmoothing(state.vertexData, ribbon.generation.hasTwist,
                                               state.smoothing);
    }

    return Result<void>::Success();
}

Result<void> PlumeUpdateRibbonVertexData(const PlumeSystemRuntimeData& data,
                                         const PlumeSystemInstance& instance, uint64 tickSerial,
                                         Span<PlumeRendererState> states) noexcept {
    if (instance.IsComplete()) {
        return Result<void>::Success();
    }

    for (PlumeRendererState& state : states) {
        if (state.kind != PlumeRendererKind::Ribbon ||
            state.ribbon.generatedTickSerial == tickSerial) {
            continue;
        }

        const PlumeRuntimeRibbonRenderer& ribbon = data.ribbonRenderers[state.index];
        const PlumeEmitterInstance& emitter = instance.Emitter(ribbon.emitter);
        if (emitter.IsComplete()) {
            continue;
        }

        if (auto made = PlumeRegenerateRibbon(ribbon, emitter.Particles().CurrentData(), tickSerial,
                                              instance.SystemName(), state.index, state.ribbon);
            !made) {
            return made;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
