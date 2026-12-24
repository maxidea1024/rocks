#pragma once

#include "AbilityEffectTestSupport.h"

#include <AbilitiesTestFixtures/TestCalculationProbe.h>
#include <AbilitiesTestFixtures/TestEffectExecution.generated.h>
#include <AbilitiesTestFixtures/TestEffectExecution.h>
#include <AbilitiesTestFixtures/TestExecutionProbe.h>
#include <AbilitiesTestFixtures/TestMagnitudeCalculation.generated.h>
#include <AbilitiesTestFixtures/TestMagnitudeCalculation.h>
#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/CalculatedMagnitude.generated.h>
#include <Abilities/CalculatedMagnitude.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectCaptureModifier.generated.h>
#include <Abilities/EffectCaptureModifier.h>
#include <Abilities/EffectExecution.generated.h>
#include <Abilities/EffectExecutionEntry.generated.h>
#include <Abilities/EffectExecutionEntry.h>
#include <Abilities/MagnitudeCalculation.generated.h>
#include <Core/Function.h>
#include <Core/Move.h>

// 직접 짠 크기와 실행 계산을 다루는 시험의 환경이다(Docs/Design/Abilities 11.4절).
namespace rocks::ability_test {

using abilities_fixture::TestCalculationProbe;
using abilities_fixture::TestEffectExecution;
using abilities_fixture::TestExecutionProbe;
using abilities_fixture::TestMagnitudeCalculation;

// data에 게임이 짠 크기를 만든다. attribute가 비었으면 수치를 잡지 않는다.
inline ObjectHandle Calculated(EffectScene& assets, ObjectHandle data, TestCalculationProbe* probe,
                               StringView attribute = {},
                               AttributeCaptureSide side = AttributeCaptureSide::Source,
                               bool snapshot = false) noexcept {
    const ObjectHandle magnitude = assets.Sub<CalculatedMagnitude>(data);
    const ObjectHandle made = assets.Sub<TestMagnitudeCalculation>(magnitude);
    TestMagnitudeCalculation& calculation = assets.Get<TestMagnitudeCalculation>(made);
    calculation.probe = probe;
    calculation.side = side;
    calculation.snapshot = snapshot;
    if (!attribute.IsEmpty()) {
        calculation.attribute = assets.Vital(attribute);
    }

    assets.Link<CalculatedMagnitude>(magnitude,
                                     assets.Get<CalculatedMagnitude>(magnitude).calculation, made);
    return magnitude;
}

// data에 계산이 없는 실행 항목을 더한다.
inline ObjectHandle AddEntry(EffectScene& assets, ObjectHandle data) noexcept {
    const ObjectHandle made = assets.Sub<EffectExecutionEntry>(data);
    assets.Append<AbilityEffect>(data, assets.Edit(data).executions, made);
    return made;
}

// data에 게임이 짠 실행 계산을 더한다. 빈 이름의 수치는 잡지 않는다. 항목을 돌려준다.
inline ObjectHandle AddExecution(EffectScene& assets, ObjectHandle data, TestExecutionProbe* probe,
                                 StringView source = {}, StringView target = {}) noexcept {
    const ObjectHandle entry = AddEntry(assets, data);
    const ObjectHandle made = assets.Sub<TestEffectExecution>(entry);
    TestEffectExecution& execution = assets.Get<TestEffectExecution>(made);
    execution.probe = probe;
    if (!source.IsEmpty()) {
        execution.source = assets.Vital(source);
    }

    if (!target.IsEmpty()) {
        execution.target = assets.Vital(target);
    }

    assets.Link<EffectExecutionEntry>(entry, assets.Get<EffectExecutionEntry>(entry).execution,
                                      made);
    return entry;
}

// 항목 entry의 계산이 읽는 수치에 변경을 더한다. magnitude가 비었으면 크기도 비워 둔다.
inline EffectCaptureModifier& AddCaptureModifier(EffectScene& assets, ObjectHandle entry,
                                                 StringView attribute, AttributeCaptureSide side,
                                                 AttributeOp op, ObjectHandle magnitude) noexcept {
    const ObjectHandle made = assets.Sub<EffectCaptureModifier>(entry);
    EffectCaptureModifier& change = assets.Get<EffectCaptureModifier>(made);
    change.attribute = assets.Vital(attribute);
    change.side = side;
    change.op = op;
    if (!magnitude.IsNull()) {
        assets.Link<EffectCaptureModifier>(made, change.magnitude, magnitude);
    }

    assets.Append<EffectExecutionEntry>(
        entry, assets.Get<EffectExecutionEntry>(entry).captureModifiers, made);
    return change;
}

// 항목 entry에 effect를 잇는다.
inline EffectLink& AddEntryLink(EffectScene& assets, ObjectHandle entry,
                                ObjectHandle effect) noexcept {
    const ObjectHandle made = assets.Sub<EffectLink>(entry);
    EffectLink& link = assets.Get<EffectLink>(made);
    assets.Link<EffectLink>(made, link.effect, effect);
    assets.Append<EffectExecutionEntry>(entry, assets.Get<EffectExecutionEntry>(entry).links, made);
    return link;
}

// 계산이 할 일을 정한다.
template <class Work>
void Calculate(Allocator& allocator, TestCalculationProbe& probe, Work work) noexcept {
    auto made =
        Function<Result<float>(const EffectCalculationContext&, EffectCaptureIndex)>::TryCreate(
            allocator, Move(work));
    if (!made) {
        platform::Fatal("Test calculation could not be made");
    }

    probe.calculate = Move(made.Value());
}

template <class Work>
void Execute(Allocator& allocator, TestExecutionProbe& probe, Work work) noexcept {
    auto made =
        Function<Result<void>(const EffectExecutionContext&, EffectExecutionOutput&)>::TryCreate(
            allocator, Move(work));
    if (!made) {
        platform::Fatal("Test execution could not be made");
    }

    probe.execute = Move(made.Value());
}

} // namespace rocks::ability_test
