// 효과 에셋이 고르는 Sparks 조건과 계산이다(Docs/Design/Abilities 9.7절).
#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"
#include "../AbilityWorldState.h"
#include "EffectScriptRunner.h"
#include "EffectScriptScope.h"
#include "EffectScriptSetup.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectDataReader.h>
#include <Abilities/EffectExecutionContext.h>
#include <Abilities/EffectRuleContext.h>
#include <Abilities/EffectRuntimeCondition.h>
#include <Abilities/EffectRuntimeExecution.h>
#include <Abilities/MagnitudeRuntimeCalculation.h>
#include <Abilities/Script/EffectConditionScript.generated.h>
#include <Abilities/Script/EffectExecutionScript.generated.h>
#include <Abilities/Script/EffectMagnitudeScript.generated.h>
#include <Abilities/Script/ScriptEffectCondition.h>
#include <Abilities/Script/ScriptEffectExecution.h>
#include <Abilities/Script/ScriptMagnitudeCalculation.h>
#include <Core/Move.h>

namespace rocks {

namespace {

using Setup = SharedPtr<const detail::EffectScriptSetup>;
using Question = detail::EffectScriptRunner::Question;

// scope의 World에 있는 setup의 객체에 묻는다.
template <class T, class V, class Invoke>
Result<V> AskEffectScript(const Setup& setup, const detail::EffectScriptScope& scope,
                          const Question& question, Invoke&& invoke) noexcept {
    const SharedPtr<detail::AbilitySystemState> state =
        detail::AbilitySystemAccess::StateOf(scope.world, scope.target.Handle());
    const auto runner =
        state && state->WorldState()
            ? state->WorldState()->effectScripts.Open(setup)
            : Result<SharedPtr<detail::EffectScriptRunner>>::Failure(ErrorCode::NotReady);
    if (!runner) {
        detail::EffectScriptRunner::Report(scope, question, runner.Error(), false);
        return Result<V>::Failure(runner.Error());
    }

    // 묻는 동안 쥔다.
    const SharedPtr<detail::EffectScriptRunner> held = runner.Value();
    return held->Ask<T, V>(scope, question, Forward<Invoke>(invoke));
}

class ScriptConditionRuntime final : public EffectRuntimeCondition {
public:
    explicit ScriptConditionRuntime(Setup setup) noexcept : setup_(Move(setup)) {
    }

    bool IsMet(EffectRuleContext& context) const noexcept override {
        const AbilitySystemComponent& target = context.Target();
        const detail::EffectScriptScope scope{.world = target.GetWorld(),
                                              .setup = *setup_,
                                              .effect = context,
                                              .target = target,
                                              .targetTags = context.TargetTags(),
                                              .condition = &context};
        const auto met = AskEffectScript<EffectConditionScript, bool>(
            setup_, scope, {"ReceiveCanApply", "the effect is not applied"},
            [](EffectConditionScript& object) noexcept {
                return GeneratedType<EffectConditionScript>::RocksScriptCall_ReceiveCanApply(
                    object);
            });
        return met && met.Value();
    }

private:
    Setup setup_;
};

class ScriptCalculationRuntime final : public MagnitudeRuntimeCalculation {
public:
    explicit ScriptCalculationRuntime(Setup setup) noexcept : setup_(Move(setup)) {
    }

    Result<float> Calculate(const EffectCalculationContext& context) const noexcept override {
        const AbilitySystemComponent& target = context.Target();
        const detail::EffectScriptScope scope{.world = target.GetWorld(),
                                              .setup = *setup_,
                                              .effect = context,
                                              .target = target,
                                              .targetTags = context.TargetTags(),
                                              .calculation = &context};
        return AskEffectScript<EffectMagnitudeScript, float>(
            setup_, scope, {"ReceiveCalculate", "the magnitude is unknown"},
            [](const EffectMagnitudeScript& object) noexcept {
                return GeneratedType<EffectMagnitudeScript>::RocksScriptCall_ReceiveCalculate(
                    object);
            });
    }

private:
    Setup setup_;
};

class ScriptExecutionRuntime final : public EffectRuntimeExecution {
public:
    explicit ScriptExecutionRuntime(Setup setup) noexcept : setup_(Move(setup)) {
    }

    Result<void> Execute(const EffectExecutionContext& context,
                         EffectExecutionOutput& output) const noexcept override {
        const AbilitySystemComponent& target = context.Target();
        const detail::EffectScriptScope scope{.world = target.GetWorld(),
                                              .setup = *setup_,
                                              .effect = context,
                                              .target = target,
                                              .targetTags = context.TargetTags(),
                                              .calculation = &context,
                                              .execution = &context,
                                              .output = &output};
        return AskEffectScript<EffectExecutionScript, void>(
            setup_, scope, {"ReceiveExecute", "its changes are discarded"},
            [](EffectExecutionScript& object) noexcept {
                return GeneratedType<EffectExecutionScript>::RocksScriptCall_ReceiveExecute(object);
            });
    }

private:
    Setup setup_;
};

} // namespace

// --- ScriptEffectCondition ---

ScriptEffectCondition::ScriptEffectCondition(Allocator& allocator) noexcept
    : EffectCondition(allocator) {
}

ScriptEffectCondition::~ScriptEffectCondition() noexcept = default;

Result<UniquePtr<EffectRuntimeCondition>>
ScriptEffectCondition::CreateRuntimeCondition(EffectDataReader& reader) const noexcept {
    auto setup = detail::EffectScriptSetup::Make(
        reader, {scriptClass.Id(), TypeIdOf<EffectConditionScript>(), values});
    return setup ? reader.MakeCondition<ScriptConditionRuntime>(Move(setup.Value()))
                 : Result<UniquePtr<EffectRuntimeCondition>>::Failure(setup.Error());
}

// --- ScriptMagnitudeCalculation ---

ScriptMagnitudeCalculation::ScriptMagnitudeCalculation(Allocator& allocator) noexcept
    : MagnitudeCalculation(allocator), captures(allocator) {
}

ScriptMagnitudeCalculation::~ScriptMagnitudeCalculation() noexcept = default;

Result<UniquePtr<MagnitudeRuntimeCalculation>>
ScriptMagnitudeCalculation::CreateRuntimeCalculation(EffectDataReader& reader) const noexcept {
    auto setup = detail::EffectScriptSetup::Make(
        reader, {scriptClass.Id(), TypeIdOf<EffectMagnitudeScript>(), values, captures.View()});
    return setup ? reader.MakeCalculation<ScriptCalculationRuntime>(Move(setup.Value()))
                 : Result<UniquePtr<MagnitudeRuntimeCalculation>>::Failure(setup.Error());
}

// --- ScriptEffectExecution ---

ScriptEffectExecution::ScriptEffectExecution(Allocator& allocator) noexcept
    : EffectExecution(allocator), captures(allocator) {
}

ScriptEffectExecution::~ScriptEffectExecution() noexcept = default;

Result<UniquePtr<EffectRuntimeExecution>>
ScriptEffectExecution::CreateRuntimeExecution(EffectDataReader& reader) const noexcept {
    auto setup = detail::EffectScriptSetup::Make(
        reader, {scriptClass.Id(), TypeIdOf<EffectExecutionScript>(), values, captures.View()});
    return setup ? reader.MakeExecution<ScriptExecutionRuntime>(Move(setup.Value()))
                 : Result<UniquePtr<EffectRuntimeExecution>>::Failure(setup.Error());
}

} // namespace rocks
