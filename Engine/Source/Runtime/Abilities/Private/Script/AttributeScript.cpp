#include "../AbilitySystemState.h"
#include "../AttributeNode.h"
#include "../AttributeSetRecord.h"
#include "../AttributeTable.h"
#include "AbilityScriptCall.h"
#include "AbilityScriptValues.h"
#include "AttributeScript.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/AttributeSet.h>
#include <Abilities/Script/AttributeScriptExecution.generated.h>
#include <Abilities/Script/AttributeScriptExecution.h>
#include <Core/Diagnostics/Log.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

using Receiver = AttributeScriptFunction;
using GeneratedSet = GeneratedType<AttributeSet>;

// key는 묶음의 hook이 받은 것이라 붙어 있는 수치다.
AttributeRef RefOf(const AttributeSetRecord& record, const AttributeKey& key) noexcept {
    const AttributeNode* const node = record.table->Find(key);
    return node != nullptr ? AttributeScript::RefTo(*node) : AttributeRef{};
}

AttributeScriptExecution ExecutionOf(const AttributeSetRecord& record,
                                     const AttributeExecution& execution) noexcept {
    World& world = record.table->Component().GetWorld();
    AttributeScriptExecution made(world.Objects().ObjectAllocator());
    made.attribute = RefOf(record, execution.attribute);
    made.op = execution.op;
    made.magnitude = execution.magnitude;
    made.old = execution.old;
    made.now = execution.now;
    made.effect = execution.effect;
    made.effectAsset.asset = execution.data.asset;
    made.instigator = WeakObjectRef<Actor>(execution.context.instigator);
    made.causer = WeakObjectRef<Actor>(execution.context.causer);
    made.sourceObject = AbilityScriptValues::ToObject(world, execution.context.sourceObject);
    made.level = execution.level;
    made.stacks = execution.stacks;
    return made;
}

} // namespace

bool AttributeScript::Overrides(const AttributeSet& set, AttributeSetRecord* record,
                                AttributeScriptFunction function) noexcept {
    // Sparks 클래스의 묶음을 만들 때 함수를 모두 찾아 두었다.
    const bool overrides =
        record != nullptr && record->isScript &&
        QueryScriptOverride(set, record->table->Owner().WorldState()->attributeFunctions.Value().Id(
                                     function)) == ScriptOverrideCheck::Overridden;
    if (overrides) {
        record->table->Refresh(*record);
    }

    return overrides;
}

// --- 묻기 ---

void AttributeScript::ReportAnswer(AttributeSetRecord& record, AttributeScriptFunction function,
                                   ErrorCode error, StringView consequence) noexcept {
    const uint32 bit = 1u << static_cast<uint32>(function);
    if ((record.reportedScripts & bit) != 0) {
        return;
    }

    record.reportedScripts |= bit;
    Log::Warning(LogAbilities,
                 "'{Function}' of attribute set {Set} did not answer ({Error}); {Consequence}. "
                 "More failures of it are not reported",
                 AttributeScriptFunctions::Name(function), record.type.Name(), ErrorCodeName(error),
                 consequence);
}

template <class T>
Optional<T> AttributeScript::ReadAnswer(AttributeSetRecord& record,
                                        AttributeScriptFunction function, StringView consequence,
                                        const ScriptCallOutcome<Result<T>>& outcome) noexcept {
    const ErrorCode error = outcome.called ? outcome.value.Value().Error() : outcome.reason;
    if (error != ErrorCode::None) {
        ReportAnswer(record, function, error, consequence);
        return {};
    }

    return Optional<T>(outcome.value.Value().Value());
}

float AttributeScript::Clamp(const AttributeSet& set, AttributeSetRecord* record,
                             AttributeScriptFunction function, const AttributeKey& attribute,
                             float value) noexcept {
    if (!Overrides(set, record, function)) {
        return value;
    }

    constexpr StringView Consequence("the value is not clamped");
    const AttributeRef ref = RefOf(*record, attribute);
    const Optional<float> clamped =
        function == Receiver::ClampBase
            ? ReadAnswer(*record, function, Consequence,
                         GeneratedSet::RocksScriptCall_ReceiveClampBase(set, ref, value))
            : ReadAnswer(*record, function, Consequence,
                         GeneratedSet::RocksScriptCall_ReceiveClampCurrent(set, ref, value));
    return clamped.ValueOr(value);
}

bool AttributeScript::CanExecute(AttributeSet& set, AttributeSetRecord* record,
                                 AttributeExecution& execution) noexcept {
    const bool asks = Overrides(set, record, Receiver::CanExecute);
    const bool asksMagnitude = Overrides(set, record, Receiver::ExecutionMagnitude);
    if (!asks && !asksMagnitude) {
        return true;
    }

    constexpr StringView Consequence("the change is refused");
    const AttributeScriptExecution shown = ExecutionOf(*record, execution);
    if (asks && !ReadAnswer(*record, Receiver::CanExecute, Consequence,
                            GeneratedSet::RocksScriptCall_ReceiveCanExecute(set, shown))
                     .ValueOr(false)) {
        return false;
    }

    if (!asksMagnitude) {
        return true;
    }

    const Optional<float> magnitude =
        ReadAnswer(*record, Receiver::ExecutionMagnitude, Consequence,
                   GeneratedSet::RocksScriptCall_ReceiveExecutionMagnitude(set, shown));
    if (magnitude.HasValue()) {
        execution.magnitude = magnitude.Value();
    }

    return magnitude.HasValue();
}

AttributeStackRule AttributeScript::StackRule(const AttributeSet& set, AttributeSetRecord* record,
                                              const AttributeKey& attribute) noexcept {
    if (!Overrides(set, record, Receiver::StackRule)) {
        return AttributeStackRule::All;
    }

    const auto outcome =
        GeneratedSet::RocksScriptCall_ReceiveStackRule(set, RefOf(*record, attribute));
    if (!outcome.called) {
        ReportAnswer(*record, Receiver::StackRule, outcome.reason, "every modifier counts");
        return AttributeStackRule::All;
    }

    return outcome.value.Value();
}

// --- 알리기 ---

void AttributeScript::TellChanged(AttributeSet& set, AttributeSetRecord* record,
                                  AttributeScriptFunction function, const AttributeKey& attribute,
                                  float old, float now) noexcept {
    if (!Overrides(set, record, function)) {
        return;
    }

    // 오류는 스크립트 쪽이 남긴다.
    const AttributeRef ref = RefOf(*record, attribute);
    if (function == Receiver::BaseChanged) {
        (void)GeneratedSet::RocksScriptCall_ReceiveBaseChanged(set, ref, old, now);
    } else {
        (void)GeneratedSet::RocksScriptCall_ReceiveCurrentChanged(set, ref, old, now);
    }
}

void AttributeScript::TellExecuted(AttributeSet& set, AttributeSetRecord* record,
                                   const AttributeExecution& execution) noexcept {
    if (Overrides(set, record, Receiver::EffectExecuted)) {
        (void)GeneratedSet::RocksScriptCall_ReceiveEffectExecuted(set,
                                                                  ExecutionOf(*record, execution));
    }
}

// --- 이름 ---

const AttributeNode* AttributeScript::Find(AttributeSetRecord* record, StringView function,
                                           StringView name) noexcept {
    constexpr StringView Type("AttributeSet");
    if (record == nullptr) {
        AbilityScriptCall{Type, function}.Warn(ErrorCode::NotReady);
        return nullptr;
    }

    record->table->Refresh(*record);
    const AttributeKey key = AttributeKey::Find(record->type.Schema(), name);
    const AttributeNode* const node = record->table->Find(key);
    if (node == nullptr && !key.IsValid()) {
        AbilityScriptCall{Type, function}.Warn(ErrorCode::NotFound);
    } else if (node == nullptr && !record->reportedUnattached) {
        record->reportedUnattached = true;
        Log::Warning(LogAbilities,
                     "Attribute {Set}.{Attribute} was added while the set was attached; it has no "
                     "value until the set is attached again",
                     record->type.Name(), name);
    }

    return node;
}

AttributeRef AttributeScript::RefTo(const AttributeNode& node) noexcept {
    AttributeRef made;
    made.set = ClassRef<AttributeSet>(node.set->type.Id());
    made.attribute = node.scriptName;
    return made;
}

} // namespace rocks::detail
