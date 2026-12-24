// ActiveEffectList의 부분이다: 즉시 효과와 주기 효과가 바탕값에 하는 일
// (Docs/Design/Abilities 4.2·5.6절).

#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "ActiveEffectList.h"
#include "AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeExecution.h>
#include <Abilities/EffectExecutionContext.h>
#include <Abilities/EffectExecutionOutput.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

namespace {

void ReportSkippedExecution(const EffectSpecState& spec, ErrorCode error) noexcept {
    Log::Error(LogAbilities, "Ability Effect ({Asset}) skips one execution: {Error}",
               spec.Effect().name, ErrorCodeName(error));
}

// 실행이 수치를 바꿀 수 있는 효과인지다. 효과를 잇기만 하는 항목은 바꾸지 못한다.
bool CanChangeAttributes(const AbilityEffectTemplate& data) noexcept {
    for (const EffectExecutionTemplate& entry : data.executions) {
        if (entry.execution) {
            return true;
        }
    }

    return !data.modifiers.IsEmpty();
}

} // namespace

// 실행 한 번이 하는 동안 모으는 것이다.
struct ActiveEffectList::Execution {
    Execution(const EffectSpecState& applied, const AbilityEffectHandle& active,
              Allocator& allocator) noexcept
        : spec(applied), effect(active), cueMagnitudes(allocator), links(allocator),
          others(allocator) {
    }

    const EffectSpecState& spec;
    AbilityEffectHandle effect;
    // 신호마다, 그 신호가 보내는 수치에 실제로 한 크기의 합이다.
    Array<float> cueMagnitudes;
    // 이어서 걸 효과가 있는 항목의 번호다.
    Array<uint32> links;
    // 이 실행으로 수치가 바뀐 다른 컴포넌트다.
    Array<SharedPtr<AbilitySystemState>> others;
    // 쓰지 못한 변경의 수다. 막은 것은 세지 않는다.
    uint32 failed = 0;
    // 바탕값을 하나라도 바꿨다.
    bool changed = false;
    bool handlesCues = false;
};

void ActiveEffectList::ExecutePeriodic(ActiveEffect& effect) noexcept {
    // 실행하는 동안 게임 코드가 이 효과에 쌓으면 적용 값이 통째로 바뀐다. 이번 실행은 앞의 것으로
    // 끝낸다. 레벨이나 넣은 크기만 고치면 남은 변경부터 새 크기다. UE와 같다.
    const EffectRuleCalls rules = RulesOf(effect);
    const SharedPtr<EffectSpecState>& spec = rules.spec;
    auto prepared = spec->CaptureTargetTags(owner_);
    if (prepared) {
        prepared = spec->RecaptureMissing(owner_);
    }

    if (!prepared) {
        ReportSkippedExecution(*spec, prepared.Error());
        return;
    }

    // 셈하지 못하면 이번만 건너뛴다. 까닭은 로그에 있다.
    if (!effect.attachment->Recalculate()) {
        return;
    }

    if (auto executed = Execute(rules); !executed) {
        ReportSkippedExecution(*spec, executed.Error());
    }
}

Result<uint32> ActiveEffectList::Execute(const EffectRuleCalls& calls) noexcept {
    using Executed = Result<uint32>;
    const SharedPtr<EffectSpecState>& spec = calls.spec;
    const AbilityEffectHandle effect = calls.effect;
    const AbilityEffectTemplate& data = spec->Effect();
    Execution execution(*spec, effect, *allocator_);
    if (auto sized = execution.cueMagnitudes.TryResize(data.cues.Size()); !sized) {
        return Executed::Failure(sized.Error());
    }

    if (auto reserved = execution.links.TryReserve(data.executions.Size()); !reserved) {
        return Executed::Failure(reserved.Error());
    }

    // 즉시 효과의 원본은 AppliedToTarget을 받는다.
    const SharedPtr<AbilitySystemState> source =
        effect.IsNull() ? SharedPtr<AbilitySystemState>{}
                        : AbilitySystemAccess::StateOf(owner_.Component().GetWorld(),
                                                       spec->context.sourceComponent);
    for (usize index = 0; index < data.modifiers.Size(); ++index) {
        const EffectModifierTemplate& modifier = data.modifiers[index];
        const EffectSpecState::ModifierValue value = spec->Modifiers()[index];
        if (value.known && modifier.sourceTags.Matches(spec->SourceTags()) &&
            modifier.targetTags.Matches(spec->TargetTags())) {
            ChangeBase(execution, modifier.attribute, modifier.op, value.stacked);
        }
    }

    for (uint32 index = 0; index < static_cast<uint32>(data.executions.Size()); ++index) {
        RunExecution(execution, index);
    }

    // 여기까지 부른 게임 코드는 묶음의 hook과 계산뿐이라 컴포넌트가 World를 떠나지 못한다.
    if (!execution.handlesCues &&
        (execution.changed || !data.cueNeedsModifier || !CanChangeAttributes(data))) {
        owner_.Cues().Execute(*spec, execution.cueMagnitudes.View());
    }

    // 변경을 모두 한 뒤에 한 번 알린다.
    owner_.Attributes().FlushWith(execution.others);
    for (const uint32 index : execution.links) {
        ActiveEffect* const attached = effect.IsNull() ? nullptr : FindMutable(effect.serial);
        if (attached != nullptr || effect.IsNull()) {
            ApplyLinks(*spec, data.executions[index].links, EffectSpecState::LinkedData::Fresh,
                       attached);
        }
    }

    CancelAbilities(*spec, EffectCancelWhen::Executed);
    calls.ForEach([&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        // 떨어진 효과의 규칙은 이미 OnRemoved를 받았다.
        const bool lives = !closing_ && (effect.IsNull() || Find(effect.serial) != nullptr);
        if (lives) {
            rule.OnExecuted(context);
        }

        return lives;
    });
    AbilityEffectEvent event = MakeEvent(AbilityEffectEventKind::Executed, *spec, nullptr);
    event.effect = effect;
    owner_.NotifyEffect(event);
    if (source) {
        event.kind = AbilityEffectEventKind::ExecutedOnTarget;
        source->NotifyEffect(event);
    }

    return Executed::Success(execution.failed);
}

void ActiveEffectList::ChangeBase(Execution& execution, const AttributeKey& attribute,
                                  AttributeOp op, float magnitude) noexcept {
    const EffectSpecState& spec = execution.spec;
    const AbilityEffectTemplate& data = spec.Effect();
    const AbilityEffectContext& context = spec.context;
    AttributeExecution change{.attribute = attribute,
                              .op = op,
                              .magnitude = magnitude,
                              .effect = execution.effect,
                              .data = data,
                              .context = context,
                              .level = spec.level,
                              .stacks = spec.stackCount};
    const AttributeCause cause{data.asset, execution.effect, context.instigator, context.causer,
                               context.sourceComponent};
    const auto executed = owner_.Attributes().Execute(change, cause, execution.others);
    if (!executed) {
        ++execution.failed;
        return;
    }

    if (!executed.Value()) {
        return;
    }

    execution.changed = true;
    for (usize cue = 0; cue < data.cues.Size(); ++cue) {
        if (data.cues[cue].magnitude == attribute) {
            execution.cueMagnitudes[cue] += change.magnitude;
        }
    }
}

void ActiveEffectList::RunExecution(Execution& execution, uint32 index) noexcept {
    const EffectSpecState& spec = execution.spec;
    const AbilityEffectTemplate& data = spec.Effect();
    const EffectExecutionTemplate& entry = data.executions[index];
    EffectExecutionOutput output(*allocator_);
    if (entry.execution) {
        if (auto calculated = Calculate(execution, entry, output); !calculated) {
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) skips its execution {Item}, which failed: {Error}",
                       data.name, index, ErrorCodeName(calculated.Error()));
            return;
        }
    } else {
        output.ApplyLinks();
    }

    for (const EffectExecutionOutput::Change& change : output.changes_) {
        ChangeBase(execution, change.attribute, change.op, change.magnitude);
    }

    execution.handlesCues = execution.handlesCues || output.handlesCues_;
    if (output.appliesLinks_ && !entry.links.IsEmpty()) {
        // 자리는 미리 잡았다.
        (void)execution.links.TryPushBack(index);
    }
}

Result<void> ActiveEffectList::Calculate(const Execution& execution,
                                         const EffectExecutionTemplate& entry,
                                         EffectExecutionOutput& output) noexcept {
    const EffectSpecState& spec = execution.spec;
    Array<CapturedAttribute> adjusted(*allocator_);
    if (!entry.captureModifiers.IsEmpty()) {
        if (auto made = spec.AdjustCaptures(owner_, entry, adjusted); !made) {
            return made;
        }
    }

    const EffectExecutionContext context(
        owner_, spec, entry.captureModifiers.IsEmpty() ? spec.Captured() : adjusted.View(),
        execution.effect, owner_.Random());
    const auto executed = [&]() noexcept {
        const AttributeSolver::Calculation calculating;
        return entry.execution->Execute(context, output);
    }();
    if (!executed) {
        return Result<void>::Failure(executed.Error());
    }

    return output.Finish(spec.Effect().scaleByStacks ? spec.stackCount : 1);
}

} // namespace rocks::detail
