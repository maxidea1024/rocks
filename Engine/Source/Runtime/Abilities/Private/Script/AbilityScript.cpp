#include "../AbilityInstance.h"
#include "../AbilityList.h"
#include "../AbilitySystemState.h"
#include "AbilityScript.h"
#include "AbilityScriptValues.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityEffectSpecObject.generated.h>
#include <Abilities/Script/AbilityScriptEvent.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Object/ScriptProxy.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

using Function = AbilityScriptFunction;
using Generated = GeneratedType<Ability>;

World& ScriptWorldOf(const AbilityInstance& instance) noexcept {
    return instance.list.Owner().Component().GetWorld();
}

} // namespace

bool AbilityScript::Overrides(const Ability& ability, const AbilityInstance* instance,
                              AbilityScriptFunction function) noexcept {
    // Sparks 클래스의 객체를 만들 때 함수를 모두 찾아 두었다.
    return instance != nullptr && instance->isScript &&
           QueryScriptOverride(ability, instance->list.ScriptFunctions().Id(function)) ==
               ScriptOverrideCheck::Overridden;
}

// --- 묻기 ---

void AbilityScript::ReportAnswer(AbilityInstance& instance, StringView function,
                                 ErrorCode error) noexcept {
    if (instance.reportedScript) {
        return;
    }

    instance.reportedScript = true;
    Log::Warning(LogAbilities,
                 "'{Function}' of ability {Asset} did not answer ({Error}); it counts as a "
                 "refusal. More failures of this ability object are not reported",
                 function, instance.grant->asset, ErrorCodeName(error));
}

template <class Outcome>
bool AbilityScript::ReadAnswer(AbilityInstance& instance, StringView function,
                               Outcome&& outcome) noexcept {
    if (!outcome.called) {
        ReportAnswer(instance, function, outcome.reason);
        return false;
    }

    const Result<bool>& answer = outcome.value.Value();
    if (!answer) {
        ReportAnswer(instance, function, answer.Error());
        return false;
    }

    return answer.Value();
}

bool AbilityScript::CanActivate(Ability& ability, AbilityInstance* instance,
                                const AbilityActivationContext& context,
                                AbilityActivationReasons& reasons) noexcept {
    const bool asks = Overrides(ability, instance, Function::CanActivate);
    const bool asksEvent =
        context.event != nullptr && Overrides(ability, instance, Function::CanActivateFromEvent);
    if (!asks && !asksEvent) {
        return true;
    }

    // AddFailureReason이 더하는 곳이다.
    AbilityActivationReasons* const outer = instance->reasons;
    instance->reasons = &reasons;
    bool accepted = !asks || ReadAnswer(*instance, "ReceiveCanActivate",
                                        Generated::RocksScriptCall_ReceiveCanActivate(ability));
    if (accepted && asksEvent) {
        constexpr StringView Name("ReceiveCanActivateFromEvent");
        World& world = ScriptWorldOf(*instance);
        AbilityScriptEvent event(world.Objects().ObjectAllocator());
        const auto made = AbilityScriptValues::FromEvent(world, *context.event,
                                                         instance->SharedFromThis(), event);
        if (made) {
            accepted =
                ReadAnswer(*instance, Name,
                           Generated::RocksScriptCall_ReceiveCanActivateFromEvent(ability, event));
        } else {
            ReportAnswer(*instance, Name, made.Error());
            accepted = false;
        }
    }

    instance->reasons = outer;
    return accepted;
}

bool AbilityScript::CanPayExtraCost(Ability& ability, AbilityInstance* instance) noexcept {
    return !Overrides(ability, instance, Function::CanPayExtraCost) ||
           ReadAnswer(*instance, "ReceiveCanPayExtraCost",
                      Generated::RocksScriptCall_ReceiveCanPayExtraCost(ability));
}

Result<void> AbilityScript::Prepare(Ability& ability, AbilityInstance* instance,
                                    AbilityScriptFunction function,
                                    AbilityEffectSpec& spec) noexcept {
    if (!Overrides(ability, instance, function)) {
        return Result<void>::Success();
    }

    World& world = ScriptWorldOf(*instance);
    if (!instance->priceObject.IsValid()) {
        auto made = AbilityScriptValues::MakeLender(world, instance->SharedFromThis());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        instance->priceObject = Move(made.Value());
    }

    const bool isCost = function == Function::PrepareCost;
    const ObjectHandle lender = instance->priceObject.Handle();
    const auto lend = [&](AbilityEffectSpec* lent) noexcept {
        AbilityEffectSpec* previous = nullptr;
        (void)world.With<AbilityEffectSpecObject>(
            lender, [&](AbilityEffectSpecObject& object) noexcept {
                previous = AbilityScriptValues::Lend(object, lent);
            });
        return previous;
    };
    AbilityEffectSpec* const outer = lend(&spec);
    const WeakObjectRef<AbilityEffectSpecObject> object(lender);
    auto outcome = isCost ? Generated::RocksScriptCall_ReceivePrepareCost(ability, object)
                          : Generated::RocksScriptCall_ReceivePrepareCooldown(ability, object);
    (void)lend(outer);
    auto prepared =
        outcome.called ? Move(outcome.value.Value()) : Result<void>::Failure(outcome.reason);
    if (!prepared) {
        ReportAnswer(*instance, isCost ? "ReceivePrepareCost" : "ReceivePrepareCooldown",
                     prepared.Error());
    }

    return prepared;
}

// --- 알리기 ---

void AbilityScript::Activate(Ability& ability, AbilityInstance* instance,
                             const AbilityActivationContext& context) noexcept {
    if (instance == nullptr) {
        return;
    }

    // 스크립트가 능력을 끝내고 뺄 수 있다.
    const SharedPtr<AbilityInstance> held = instance->SharedFromThis();
    const uint64 run = instance->run;
    const AssetId asset = instance->grant->asset;
    bool found = true;
    bool called = false;
    ErrorCode problem = ErrorCode::None;
    if (context.event != nullptr && Overrides(ability, instance, Function::ActivateFromEvent)) {
        World& world = ScriptWorldOf(*instance);
        AbilityScriptEvent event(world.Objects().ObjectAllocator());
        if (auto made = AbilityScriptValues::FromEvent(world, *context.event, held, event); !made) {
            problem = made.Error();
        } else {
            const auto outcome =
                Generated::RocksScriptCall_ReceiveActivateFromEvent(ability, event);
            called = outcome.called;
            problem = outcome.reason;
        }
    } else if (Overrides(ability, instance, Function::Activate)) {
        const auto outcome = Generated::RocksScriptCall_ReceiveActivate(ability);
        called = outcome.called;
        problem = outcome.reason;
    } else {
        found = false;
    }

    if (called) {
        return;
    }

    if (!found) {
        Log::Warning(LogAbilities,
                     "Ability {Asset} started but has no function for it; it is cancelled. "
                     "Override ReceiveActivate, or ReceiveActivateFromEvent when only events "
                     "start it",
                     asset);
    } else {
        Log::Warning(LogAbilities,
                     "The start function of ability {Asset} failed ({Error}); it is cancelled",
                     asset, ErrorCodeName(problem));
    }

    held->list.Abort(*held, run);
}

void AbilityScript::End(Ability& ability, AbilityInstance* instance, bool cancelled) noexcept {
    if (Overrides(ability, instance, Function::End)) {
        // 오류는 스크립트 쪽이 남긴다.
        (void)Generated::RocksScriptCall_ReceiveEnd(ability, cancelled);
    }
}

void AbilityScript::Tell(Ability& ability, AbilityInstance* instance,
                         AbilityScriptFunction function) noexcept {
    if (!Overrides(ability, instance, function)) {
        return;
    }

    switch (function) {
    case Function::Granted:
        (void)Generated::RocksScriptCall_ReceiveGranted(ability);
        return;
    case Function::Removed:
        (void)Generated::RocksScriptCall_ReceiveRemoved(ability);
        return;
    case Function::AvatarSet:
        (void)Generated::RocksScriptCall_ReceiveAvatarSet(ability);
        return;
    case Function::InputPressed:
        (void)Generated::RocksScriptCall_ReceiveInputPressed(ability);
        return;
    case Function::InputReleased:
        (void)Generated::RocksScriptCall_ReceiveInputReleased(ability);
        return;
    case Function::PayExtraCost:
        (void)Generated::RocksScriptCall_ReceivePayExtraCost(ability);
        return;
    default:
        platform::Fatal("AbilityScript::Tell was given a function that returns or takes a value");
    }
}

} // namespace rocks::detail
