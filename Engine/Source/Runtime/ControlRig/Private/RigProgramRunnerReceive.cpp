#include "Nodes/RigModuleScopes.h"
#include "Nodes/RigValueConversion.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigProgramRunner.h>
#include <Core/Assert.h>

// 다른 실행기의 변수를 받는 쪽이다(Docs/Design/ControlRig 18.7절).
namespace rocks {

RigExecuteResult RigProgramRunner::ReceiveVariable(uint32 variable, const VariableSource& source,
                                                   const RigExecuteInput& input) noexcept {
    ROCKS_ASSERT(program_ != nullptr && hierarchy_ == source.runner.hierarchy_);
    module_ = input.module;
    // 키는 주는 쪽의 이름으로 적혀 있다.
    RigExecutionContext context(*hierarchy_);
    context.module_ = source.module;
    context.connections_ = source.connections;
    context.runner_ = this;
    context.remaining_ = input.maxInstructions;

    RigExecuteResult result;
    const RigValueSlot from = source.runner.Variable(source.variable);
    const RigValueSlot to = Variable(variable);
    ROCKS_ASSERT(from.IsArray() == to.IsArray());
    // 배열의 복사는 실행 중의 것과 같게 센다.
    constexpr usize BytesPerInstruction = 64;
    const uint64 cost = 1 + (from.IsArray() ? from.AsArray().ByteCount() / BytesPerInstruction : 0);
    result.isComplete = context.Spend(cost);
    if (!result.isComplete) {
        return result;
    }

    result.instructionCount = cost;
    if (!from.IsArray()) {
        rig_nodes::ConvertValues(context, from.Type(), from.Data(), to.Type(), to.Data(), 1);
        rig_nodes::ResolveElements(context, to.Type(), to.Data(), 1);
    } else if (!to.CopyFrom(from.AsArray())) {
        context.Fail(RigNodeError::OutOfMemory);
    } else if (const uint32 count = to.AsArray().Count(); count != 0) {
        rig_nodes::ResolveElements(context, to.Type(), to.Item(0), count);
    }

    if (context.errors_ != 0) {
        Record(RigNodeFailure::NoNode, context.errors_, result);
    }

    return result;
}

} // namespace rocks
