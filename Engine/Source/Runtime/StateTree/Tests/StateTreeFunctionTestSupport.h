#pragma once

#include "StateTreeDelegateTestSupport.h"

#include <StateTree/Runtime/StateTreeRuntimePropertyFunction.h>
#include <StateTree/StateTreePropertyFunction.generated.h>
#include <StateTreeTestFixtures/ProbeFunction.generated.h>
#include <StateTreeTestFixtures/ProbeFunction.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.generated.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.h>

// property function 시험 공용 도움이다(Docs/Design/StateTree 10.7절, SR4b1): ProbeFunction을 더하고
// 그 결과와 입력을 잇는다.
namespace rocks::state_tree_function_test {

using namespace state_tree_delegate_test;
using state_tree_fixture::ProbeConsideration;
using state_tree_fixture::ProbeEvaluator;
using state_tree_fixture::ProbeFunction;
using state_tree_fixture::ProbeFunctionInstanceData;

inline constexpr uint32 Executes = state_tree_exec_test::Calls(TestCall::Execute);

inline StateTreeBindingSegment FunctionField(ExecScene& exec, StringView name) noexcept {
    return FieldSegment<ProbeFunctionInstanceData>(exec, name);
}

// 에셋에 함수 name을 더하고 그 id를 준다(실패하면 빈 id). 이어진 곳이 없으면 쓰이지 않는다.
inline Guid AddFunction(ExecScene& exec, StringView name, int32 left = 0, int32 right = 0,
                        PropertyRefCallback* callback = nullptr) noexcept {
    const ObjectHandle node = exec.scene.Node<ProbeFunction>(exec.tree, name);
    ProbeFunction* function = exec.Get<ProbeFunction>(node);
    if (function == nullptr || !exec.scene.Add(exec.tree, &StateTree::propertyFunctions, node)) {
        return Guid{};
    }

    function->instance.left = left;
    function->instance.right = right;
    function->log = &exec.log;
    function->callback = callback;
    return function->id;
}

// 마지막에 더한 함수다.
inline ProbeFunction& LastFunction(ExecScene& exec) noexcept {
    const ObjectRefArray<StateTreePropertyFunction>& functions =
        exec.Get<StateTree>(exec.tree)->propertyFunctions;
    return *exec.Get<ProbeFunction>(functions[functions.Size() - 1]);
}

// 함수의 result → 대상 멤버다.
inline bool UseResult(ExecScene& exec, const Guid& function, const Guid& target,
                      StateTreeBindingSegment to) noexcept {
    return function != Guid{} && target != Guid{} &&
           Link(exec, function, FunctionField(exec, "result"), target, to);
}

// 함수의 result → probe 노드의 value다.
inline bool UseInProbe(ExecScene& exec, const Guid& function, const Guid& target) noexcept {
    return UseResult(exec, function, target, ProbeField(exec, "value"));
}

// 함수 source의 result → 함수 target의 입력 input("left"·"right")이다.
inline bool UseInFunction(ExecScene& exec, const Guid& source, const Guid& target,
                          StringView input) noexcept {
    return UseResult(exec, source, target, FunctionField(exec, input));
}

} // namespace rocks::state_tree_function_test
