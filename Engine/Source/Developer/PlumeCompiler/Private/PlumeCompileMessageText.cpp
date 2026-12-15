#include <PlumeCompiler/PlumeCompileMessageCode.h>

// 컴파일 메시지 영어 문구 틀이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절). UE에
// 같은 결함 문구가 있으면 그 문구를 따른다.
namespace rocks {

StringView PlumeCompileMessageText(PlumeCompileMessageCode code) noexcept {
    switch (code) {
    case PlumeCompileMessageCode::UnsupportedRole:
        return "This script usage can't be compiled from a stage graph yet";
    case PlumeCompileMessageCode::UnsupportedTarget:
        return "This simulation target isn't supported yet";
    case PlumeCompileMessageCode::OutputNodeMissing:
        return "The script has no output node for this stage";
    case PlumeCompileMessageCode::GraphCycle:
        return "The graph contains a cycle";
    case PlumeCompileMessageCode::DisabledNodeUsed:
        return "A disabled node's output is used but the node can't pass it through";
    case PlumeCompileMessageCode::UnsupportedNode:
        return "Node {Name} can't be compiled yet";
    case PlumeCompileMessageCode::UnsupportedType:
        return "Cannot handle type {Name}";
    case PlumeCompileMessageCode::UnsupportedFeature:
        return "{Name} isn't supported here yet";
    case PlumeCompileMessageCode::InvalidNodeProperties:
        return "The node's properties can't be read {Name}";
    case PlumeCompileMessageCode::InvalidPinValue:
        return "The pin value doesn't match its type {Name}";
    case PlumeCompileMessageCode::InvalidReadNamespace:
        return "Variable {Name} is in a namespace that isn't valid for reading";
    case PlumeCompileMessageCode::ConstantTypeMismatch:
        return "Variable {Name} is a system constant, but its type is different!";
    case PlumeCompileMessageCode::AttributeNotWritten:
        return "Variable {Name} is read but no script writes it";
    case PlumeCompileMessageCode::ExternalConstantWrite:
        return "Variable {Name} is an external constant and can't be written";
    case PlumeCompileMessageCode::InvalidWriteNamespace:
        return "Variable {Name} is in a namespace that isn't valid for writing in this stage; the "
               "write is ignored";
    case PlumeCompileMessageCode::EngineManagedWrite:
        return "Variable {Name} is managed by the engine and can't be written";
    case PlumeCompileMessageCode::TypeMismatch:
        return "Variable {Name} is used with a different type";
    case PlumeCompileMessageCode::IncompatiblePinType:
        return "A {Name} value can't be converted to this pin's type";
    case PlumeCompileMessageCode::UnresolvedConversion:
        return "The conversion types can't be resolved. Connect both sides";
    case PlumeCompileMessageCode::InvalidComponent:
        return "The conversion component {Name} doesn't exist";
    case PlumeCompileMessageCode::UnresolvedNumeric:
        return "A numeric pin was not resolved to a known type.  Numeric pins must be connected or "
               "must be converted to an explicitly typed pin in order to compile.";
    case PlumeCompileMessageCode::IncompatibleOperandTypes:
        return "The operand type {Name} doesn't match the other operands";
    case PlumeCompileMessageCode::StaticNotResolved:
        return "The static value can't be resolved at compile time";
    case PlumeCompileMessageCode::FloatNumericInput:
        return "The {Name} node cannot have float based numeric input pins.";
    case PlumeCompileMessageCode::IntegerNumericInput:
        return "The {Name} node cannot have integer based numeric input pins.";
    case PlumeCompileMessageCode::ScriptNotFound:
        return "Function call missing FunctionScript and invalid signature ({Name})";
    case PlumeCompileMessageCode::CallCycle:
        return "Function call {Name} calls a script that is already being called";
    case PlumeCompileMessageCode::CallInterfaceMismatch:
        return "Function call is stale and needs to be refreshed.";
    case PlumeCompileMessageCode::StaticSwitchSetDirectly:
        return "A switch node pin exists but is being set directly using Set node! Please use the "
               "stack UI to resolve the conflict. Output Pin: {Name}";
    case PlumeCompileMessageCode::RapidIterationType:
        return "Variable: {Name} cannot be a RapidIterationParameter input node because it isn't "
               "a supported type";
    case PlumeCompileMessageCode::RapidIterationFunctionParameter:
        return "Variable: {Name} cannot be a function parameter because it is a "
               "RapidIterationParameter type.";
    case PlumeCompileMessageCode::StaticSwitchOutOfRange:
        return "The static switch value {Name} has no matching case; the nearest case is used";
    case PlumeCompileMessageCode::PositionOperand:
        return "This operation cannot be used to for position types, as it would break large "
               "world coordinates. To resolve this error, you can explicitly truncate the "
               "position to vectors first.";
    case PlumeCompileMessageCode::AddPositions:
        return "The add operation cannot be used to add two positions. If this is intended, "
               "convert one or all of them to vectors first.";
    case PlumeCompileMessageCode::SubtractPositions:
        return "The subtract operation cannot be used for more than two positions.";
    case PlumeCompileMessageCode::MultiplyAddPositions:
        return "The MultiplyAdd operation can only use positions for the addition, not the "
               "multiplication part.";
    case PlumeCompileMessageCode::LerpPositions:
        return "The Lerp operation can only lerp between two positions, not between a "
               "position and another type.";
    case PlumeCompileMessageCode::ClampPositions:
        return "The clamp operation can only clamp between positions, not between a "
               "position and another type.";
    case PlumeCompileMessageCode::MinPositions:
        return "The min operation cannot be used for a position and a non-position type.";
    case PlumeCompileMessageCode::MaxPositions:
        return "The max operation cannot be used for a position and a non-position type.";
    case PlumeCompileMessageCode::ComparePositions:
        return "The comparison operation cannot be used for a position and a non-position "
               "type.";
    case PlumeCompileMessageCode::ScriptTooLarge:
        return "The script is too large for the VM ({Name})";
    case PlumeCompileMessageCode::InternalError:
        return "Internal compiler error in {Name}";
    case PlumeCompileMessageCode::CodeSyntax:
        return "Plume code syntax error near '{Name}'";
    case PlumeCompileMessageCode::CodeUnsupported:
        return "'{Name}' is not supported in Plume code";
    case PlumeCompileMessageCode::CodeExpressionStatement:
        return "The statement starting at '{Name}' is an expression, not an assignment or "
               "declaration";
    case PlumeCompileMessageCode::CodeTooDeep:
        return "Plume code is nested too deeply at '{Name}'";
    case PlumeCompileMessageCode::CodeUnknownName:
        return "Unknown name '{Name}' in Plume code";
    case PlumeCompileMessageCode::CodeUnknownFunction:
        return "Unknown function '{Name}' in Plume code";
    case PlumeCompileMessageCode::CodeArgumentMismatch:
        return "Function '{Name}' does not accept these arguments";
    case PlumeCompileMessageCode::CodeTypeMismatch:
        return "Plume code type mismatch at '{Name}'";
    case PlumeCompileMessageCode::CodeNotAssignable:
        return "'{Name}' cannot be assigned";
    case PlumeCompileMessageCode::CodeDuplicateName:
        return "'{Name}' is already declared";
    case PlumeCompileMessageCode::CodeLoopNotConstant:
        return "Loop variable '{Name}' must have constant bounds";
    case PlumeCompileMessageCode::CodeLoopLimit:
        return "Loop unrolls {Name} iterations, more than the limit";
    case PlumeCompileMessageCode::CodeUnknownParameterType:
        return "Cannot determine the type of parameter '{Name}'";
    case PlumeCompileMessageCode::CodeMapWriteWithoutOutput:
        return "'{Name}' is written but the node has no parameter map output";
    case PlumeCompileMessageCode::CodeGpuOnly:
        return "Custom code node {Name} is GPU only and cannot run on the CPU";
    case PlumeCompileMessageCode::CustomHlslDynamicInputMissingOutputs:
        return "Custom hlsl dynamic input signature should have one and only one output.";
    case PlumeCompileMessageCode::CustomHlslDynamicInputMissingInputs:
        return "Custom hlsl dynamic input signature should have at least one input (a parameter "
               "map).";
    case PlumeCompileMessageCode::CodeImplicitTruncation:
        return "Implicit truncation of vector type at '{Name}'";
    case PlumeCompileMessageCode::InvalidEmitterName:
        return "Emitter name {Name} isn't valid";
    case PlumeCompileMessageCode::DuplicateEmitter:
        return "Emitter {Name} appears more than once in the system";
    case PlumeCompileMessageCode::EmitterNotFound:
        return "Emitter node refers to an emitter that isn't in the system ({Name})";
    case PlumeCompileMessageCode::DuplicateEmitterRef:
        return "Emitter {Name} is placed more than once in the same system stage";
    case PlumeCompileMessageCode::EmitterRefMissing:
        return "Emitter {Name} has no emitter node in the system stage; the system graph needs "
               "to be rebuilt";
    case PlumeCompileMessageCode::DuplicateOutputNode:
        return "More than one output node has the role {Name}; only the first is compiled";
    case PlumeCompileMessageCode::StaticSwitchConstantUnresolved:
        return "Unable to determine constant value {Name} for static switch";
    case PlumeCompileMessageCode::PersistentIdsRequired:
        return "Before the Particles.ID parameter can be used, the 'Requires persistent IDs' "
               "option has to be activated in the emitter properties. Note that this comes with "
               "additional memory and CPU costs.";
    case PlumeCompileMessageCode::ParameterNotProvided:
        return "Parameter {Name} is read but nothing provides its value; it will be zero";
    case PlumeCompileMessageCode::EmitterStateNotWritten:
        return "Emitter {Name} has no execution state written by the system; it will not run";
    case PlumeCompileMessageCode::SystemStateNotWritten:
        return "The system has no execution state written by its scripts; it will not run";
    case PlumeCompileMessageCode::LiveConstantTypeMismatch:
        return "Value for {Name} has a different type than the compiled parameter; the default "
               "value is used";
    case PlumeCompileMessageCode::DuplicateParameter:
        return "Parameter {Name} is given more than once";
    }

    return StringView();
}

PlumeCompileSeverity PlumeCompileMessageSeverity(PlumeCompileMessageCode code) noexcept {
    switch (code) {
    case PlumeCompileMessageCode::StaticSwitchOutOfRange:
    case PlumeCompileMessageCode::PositionOperand:
    case PlumeCompileMessageCode::AddPositions:
    case PlumeCompileMessageCode::SubtractPositions:
    case PlumeCompileMessageCode::MultiplyAddPositions:
    case PlumeCompileMessageCode::LerpPositions:
    case PlumeCompileMessageCode::ClampPositions:
    case PlumeCompileMessageCode::MinPositions:
    case PlumeCompileMessageCode::MaxPositions:
    case PlumeCompileMessageCode::ComparePositions:
    case PlumeCompileMessageCode::CodeImplicitTruncation:
    case PlumeCompileMessageCode::InvalidWriteNamespace:
    case PlumeCompileMessageCode::DuplicateOutputNode:
    case PlumeCompileMessageCode::ParameterNotProvided:
    case PlumeCompileMessageCode::EmitterStateNotWritten:
    case PlumeCompileMessageCode::SystemStateNotWritten:
    case PlumeCompileMessageCode::LiveConstantTypeMismatch:
        return PlumeCompileSeverity::Warning;
    default:
        break;
    }

    return PlumeCompileSeverity::Error;
}

} // namespace rocks
