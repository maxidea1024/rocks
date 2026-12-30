#pragma once

#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryItemIterator.h>
#include <Ai/Eqs/EnvQueryRuntimeTest.h>
#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActorBase.h>
#include <Core/Containers/Array.h>

namespace rocks::ai_fixture {

// 시험 값 시험의 실행 시험이다(Docs/Design/AiRuntime 11.17절). item을 만든 차례 번호(dataOffset ÷
// 값 크기)로 values·secondValues·forceStates를 읽는다: forceStates 1은 통과 강제, 2는 실패 강제.
// boolMode면 values가 0보다 큰지를 bool 값으로 시험한다.
class TestEqsTestRuntime final : public EnvQueryRuntimeTest {
public:
    TestEqsTestRuntime(Allocator& allocator, EnvTestCost cost, bool actorItemsOnly,
                       bool boolMode) noexcept
        : EnvQueryRuntimeTest(allocator, cost,
                              actorItemsOnly ? static_cast<const EnvQueryItemType&>(
                                                   EnvQueryItemTypeActorBase::Get())
                                             : EnvQueryItemType::Get()),
          values(allocator), secondValues(allocator), forceStates(allocator), boolMode_(boolMode) {
    }

    void RunTest(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const float low = FloatValueMin().Value(bind);
        const float high = FloatValueMax().Value(bind);
        const bool expected = BoolValue().Value(bind);
        const usize stride = query.itemType->ValueSize();
        for (EnvQueryItemIterator it(*this, query); it; ++it) {
            const usize made = static_cast<usize>(query.items[it.Index()].dataOffset) / stride;
            const int32 force = made < forceStates.Size() ? forceStates[made] : 0;
            if (force == 1) {
                it.ForceItemState(EnvItemStatus::Passed);
                continue;
            }

            if (force == 2) {
                it.ForceItemState(EnvItemStatus::Failed);
                continue;
            }

            const float value = made < values.Size() ? values[made] : 0.0f;
            if (boolMode_) {
                it.SetScore(Purpose(), FilterType(), value > 0.0f, expected);
                continue;
            }

            it.SetScore(Purpose(), FilterType(), value, low, high);
            if (made < secondValues.Size()) {
                it.SetScore(Purpose(), FilterType(), secondValues[made], low, high);
            }
        }
    }

    Array<float> values;
    Array<float> secondValues;
    Array<int32> forceStates;

private:
    bool boolMode_ = false;
};

} // namespace rocks::ai_fixture
