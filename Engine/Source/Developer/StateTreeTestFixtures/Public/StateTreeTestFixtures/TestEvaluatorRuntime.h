#pragma once

#include <Base/Types.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>

namespace rocks::state_tree_fixture {

// 시험 evaluator 실행 노드다. live가 있으면 생존 수를 센다.
class TestEvaluatorRuntime final : public StateTreeRuntimeEvaluator {
public:
    explicit TestEvaluatorRuntime(int32* live) noexcept : live_(live) {
        if (live_ != nullptr) {
            ++*live_;
        }
    }

    ~TestEvaluatorRuntime() noexcept override {
        if (live_ != nullptr) {
            --*live_;
        }
    }

private:
    int32* live_;
};

} // namespace rocks::state_tree_fixture
