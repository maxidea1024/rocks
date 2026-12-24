#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityCueParameters.h>
#include <Abilities/Script/AbilityScriptCue.h>
#include <AbilityCues/AbilityCueActor.generated.h>
#include <AbilityCues/AbilityCueActor.h>
#include <AbilityCues/AbilityCueSubsystem.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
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

void AbilityCueActor::OnCueStarted(ObjectHandle target,
                                   const AbilityCueParameters& parameters) noexcept {
    ReceiveCueStarted(WeakObjectRef<Actor>(target), AbilityScriptCue::From(GetWorld(), parameters));
}

void AbilityCueActor::OnCueActive(ObjectHandle target,
                                  const AbilityCueParameters& parameters) noexcept {
    ReceiveCueActive(WeakObjectRef<Actor>(target), AbilityScriptCue::From(GetWorld(), parameters));
}

void AbilityCueActor::OnCueExecuted(ObjectHandle target,
                                    const AbilityCueParameters& parameters) noexcept {
    ReceiveCueExecuted(WeakObjectRef<Actor>(target),
                       AbilityScriptCue::From(GetWorld(), parameters));
}

void AbilityCueActor::OnCueRemoved(ObjectHandle target,
                                   const AbilityCueParameters& parameters) noexcept {
    ReceiveCueRemoved(WeakObjectRef<Actor>(target), AbilityScriptCue::From(GetWorld(), parameters));
}

bool AbilityCueActor::OnRecycle() noexcept {
    const auto found = GetWorld().Objects().Types().FindFunctionByName(TypeIdOf<AbilityCueActor>(),
                                                                       "ReceiveRecycle");
    if (!found) {
        // 이 클래스의 객체가 있으면 함수도 등록되어 있다.
        platform::Fatal("A script function of AbilityCueActor is not registered");
    }

    if (QueryScriptOverride(*this, found.Value().Schema().id) != ScriptOverrideCheck::Overridden) {
        return true;
    }

    const auto outcome = GeneratedType<AbilityCueActor>::RocksScriptCall_ReceiveRecycle(*this);
    const ErrorCode error = outcome.called ? outcome.value.Value().Error() : outcome.reason;
    if (error == ErrorCode::None) {
        return outcome.value.Value().Value();
    }

    Log::Warning(LogAbilities,
                 "'ReceiveRecycle' of ability cue actor {Actor} did not answer ({Error}); the "
                 "actor is destroyed instead of being used again",
                 GetWorld().GetEntityId(Handle()), ErrorCodeName(error));
    return false;
}

// --- Sparks가 재정의하는 함수 ---

void AbilityCueActor::ReceiveCueStarted(WeakObjectRef<Actor>, const AbilityScriptCue&) noexcept {
}

void AbilityCueActor::ReceiveCueActive(WeakObjectRef<Actor>, const AbilityScriptCue&) noexcept {
}

void AbilityCueActor::ReceiveCueExecuted(WeakObjectRef<Actor>, const AbilityScriptCue&) noexcept {
}

void AbilityCueActor::ReceiveCueRemoved(WeakObjectRef<Actor>, const AbilityScriptCue&) noexcept {
}

Result<bool> AbilityCueActor::ReceiveRecycle() noexcept {
    return Result<bool>::Success(true);
}

} // namespace rocks
