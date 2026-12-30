#include <Renderer/RendererSharedSlots.h>

#include <Core/Diagnostics/Log.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

Result<void> RegisterRendererSharedConstantSlots(SharedConstantSlotTable& table) noexcept {
    for (const SharedConstantSlotDesc& slot : RendererSharedConstantSlots()) {
        // 같은 호스트에서 모듈을 다시 시작하면 같은 선언이 이미 있다(그대로 쓴다).
        if (auto existing = table.FindByName(slot.name); existing) {
            const SharedConstantSlotDesc* found = table.At(existing.Value());
            if (found != nullptr && found->layout == slot.layout &&
                found->lifetime == slot.lifetime) {
                continue;
            }
        }

        const char* reason = nullptr;
        if (auto registered = table.Register(slot, &reason); !registered) {
            Log::Error(LogRenderer,
                       "Renderer shared constant slot {Slot} could not be registered: {Error} "
                       "({Reason})",
                       slot.name, ErrorCodeName(registered.Error()),
                       reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(registered.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
