#include "PlumeAllocator.h"

#include <Plume/PlumeEmitterInstance.h>

namespace rocks {

PlumeEmitterInstance::PlumeEmitterInstance() noexcept : spawnRequests_(detail::PlumeAllocator()) {
}

PlumeExecutionState PlumeEmitterInstance::ExecutionState() const noexcept {
    return state_;
}

void PlumeEmitterInstance::SetExecutionState(PlumeExecutionState state) noexcept {
    if (state_ != PlumeExecutionState::Disabled) {
        state_ = state;
    }
}

bool PlumeEmitterInstance::IsComplete() const noexcept {
    return state_ == PlumeExecutionState::Complete || state_ == PlumeExecutionState::Disabled;
}

void PlumeEmitterInstance::InitializeState(PlumeExecutionState state) noexcept {
    state_ = state;
}

Span<const PlumeSpawnRequest> PlumeEmitterInstance::SpawnRequests() const noexcept {
    return spawnRequests_.View();
}

Span<PlumeSpawnRequest> PlumeEmitterInstance::MutableSpawnRequests() noexcept {
    return spawnRequests_.View();
}

Result<void> PlumeEmitterInstance::ResetSpawnRequests(usize count) noexcept {
    if (auto resized = spawnRequests_.TryResize(count); !resized) {
        return resized;
    }

    for (PlumeSpawnRequest& request : spawnRequests_) {
        request = PlumeSpawnRequest{};
    }

    return Result<void>::Success();
}

const PlumeEngineEmitterFrame& PlumeEmitterInstance::Frame() const noexcept {
    return frame_;
}

PlumeEngineEmitterFrame& PlumeEmitterInstance::MutableFrame() noexcept {
    return frame_;
}

void PlumeEmitterInstance::HandleCompletion() noexcept {
    SetExecutionState(PlumeExecutionState::Complete);
    for (PlumeSpawnRequest& request : spawnRequests_) {
        request = PlumeSpawnRequest{};
    }
}

} // namespace rocks
