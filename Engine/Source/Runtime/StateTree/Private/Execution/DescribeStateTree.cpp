#include <StateTree/Execution/DescribeStateTree.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

namespace {

constexpr usize DescriptionIndentSize = 2;

StringBuilderBase& DescriptionLine(uint32 depth, StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppendRepeated(' ', depth * DescriptionIndentSize));
    return out;
}

// 번호 begin부터 num개의 task 가운데 켜진 것이다.
void DescribeTasks(const StateTreeTemplate& templ, usize begin, usize num, StringView label,
                   uint32 depth, StringBuilderBase& out) noexcept {
    for (usize index = begin; index < begin + num; ++index) {
        const auto& task = static_cast<const StateTreeRuntimeTask&>(templ.Node(index));
        if (task.TaskEnabled()) {
            DescriptionLine(depth, out).AppendFormat("{}: {}\n", label, task.NodeName());
        }
    }
}

// tree의 이름과 전역 노드다.
void DescribeTree(const StateTreeTemplate& templ, uint32 depth, StringBuilderBase& out) noexcept {
    DescriptionLine(depth, out).AppendFormat("State tree: {}\n", templ.AssetName());
    const usize evaluatorsEnd = usize{templ.EvaluatorsBegin()} + templ.EvaluatorsNum();
    for (usize index = templ.EvaluatorsBegin(); index < evaluatorsEnd; ++index) {
        DescriptionLine(depth + 1, out)
            .AppendFormat("evaluator: {}\n", templ.Node(index).NodeName());
    }

    DescribeTasks(templ, templ.GlobalTasksBegin(), templ.GlobalTasksNum(), "global task", depth + 1,
                  out);
}

} // namespace

void DescribeStateTree(const StateTreeInstanceData& data, StringBuilderBase& out) noexcept {
    const StateTreeTemplate* const root = data.Template();
    if (root == nullptr) {
        out.Append("State tree: none\n");
        return;
    }

    const StateTreeExecutionState& state = data.ExecutionState();
    out.AppendFormat("Status: {}\n", state.treeRunStatus == StateTreeRunStatus::Unset
                                         ? StringView("Not running")
                                         : StateTreeRunStatusName(state.treeRunStatus));
    if (state.treeRunStatus != StateTreeRunStatus::Running) {
        out.AppendFormat("State tree: {}\n", root->AssetName());
        return;
    }

    const StateTreeActiveStates& active = state.activeStates;
    if (active.IsEmpty()) {
        // 시작하면서 전역 노드만 돈다.
        DescribeTree(*root, 0, out);
        return;
    }

    for (uint32 index = 0; index < active.Num(); ++index) {
        const StateTreeTemplate* const templ = data.TemplateOf(active.TreeOf(index));
        if (templ == nullptr) {
            continue;
        }

        if (active.BeginsTree(index)) {
            DescribeTree(*templ, index, out);
        }

        const StateTreeStateHandle handle = active[index].state;
        DescriptionLine(index, out).AppendFormat("[{}]\n", templ->StateName(handle));
        const StateTreeCompactState& compact = templ->States()[handle.index];
        DescribeTasks(*templ, compact.tasksBegin, compact.tasksNum, "task", index + 1, out);
    }
}

} // namespace rocks
