#include <ControlRigTools/ControlRigFunctionConversion.h>

namespace rocks {

StringView ControlRigConversionMessage(ControlRigConversionProblem problem) noexcept {
    switch (problem) {
    case ControlRigConversionProblem::ManyExecutionInputs:
        return "The collapsed graph has more than one execution input. A function has one";
    case ControlRigConversionProblem::ManyExecutionOutputs:
        return "The collapsed graph has more than one execution output. A function has one";
    case ControlRigConversionProblem::ExecutionLeavesEarly:
        return "Execution leaves the graph from inside a branch, a loop or a sequence. The nodes "
               "after a function always run";
    case ControlRigConversionProblem::ExecutionEndsInside:
        return "Execution ends inside another collapsed graph, so nothing can be connected after "
               "it";
    case ControlRigConversionProblem::LoopIsOutside:
        return "The node leaves a loop that is outside the graph";
    case ControlRigConversionProblem::HasEvent:
        return "A function cannot contain an event";
    case ControlRigConversionProblem::TypeUnknown:
        return "The type of the pin is not known";
    case ControlRigConversionProblem::UsesLocalVariable:
        return "The node uses a local variable of the function";
    case ControlRigConversionProblem::VariableNotLinked:
        return "The function uses a variable of its rig that is not linked to a variable of this "
               "rig";
    case ControlRigConversionProblem::VariableLinkedOtherwise:
        return "The function calls a function of this rig with other variables";
    case ControlRigConversionProblem::HasOrphanedPin:
        return "The node has a pin that no longer exists";
    case ControlRigConversionProblem::FunctionMissing:
        return "The function does not exist or cannot be read";
    case ControlRigConversionProblem::FunctionCallsItself:
        return "The function calls itself";
    case ControlRigConversionProblem::OutputIsConditional:
        return "The outputs are set inside a branch, a loop or a sequence";
    case ControlRigConversionProblem::OutputReadBeforeCall:
        return "The node reads an output where the function may not have run yet";
    case ControlRigConversionProblem::OutputFeedsInput:
        return "An output comes back into this input. A function needs all of its inputs before "
               "it runs";
    case ControlRigConversionProblem::InputNotReady:
        return "The node that makes the value of this input does not run before the function";
    case ControlRigConversionProblem::VariableChangedAcross:
        return "A node changes a variable through this pin. A function would change a copy. Put "
               "the "
               "Get Variable node on the same side as the node that changes it";
    case ControlRigConversionProblem::None:
        break;
    }

    return StringView();
}

} // namespace rocks
