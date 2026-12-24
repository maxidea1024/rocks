#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/AbilityCueSubsystem.h>
#include <World/World.h>

namespace rocks {

AbilityCueActor::AbilityCueActor(Allocator& allocator) noexcept : Actor(allocator) {
}

AbilityCueActor::~AbilityCueActor() noexcept {
}

void AbilityCueActor::FinishCue() noexcept {
    if (!HasWorld()) {
        return;
    }

    if (auto* const cues = GetWorld().GetSubsystem<AbilityCueSubsystem>()) {
        cues->FinishActor(Handle());
    }
}

void AbilityCueActor::OnCueStarted(ObjectHandle, const AbilityCueParameters&) noexcept {
}

void AbilityCueActor::OnCueActive(ObjectHandle, const AbilityCueParameters&) noexcept {
}

void AbilityCueActor::OnCueExecuted(ObjectHandle, const AbilityCueParameters&) noexcept {
}

void AbilityCueActor::OnCueRemoved(ObjectHandle, const AbilityCueParameters&) noexcept {
}

bool AbilityCueActor::OnRecycle() noexcept {
    return true;
}

} // namespace rocks
