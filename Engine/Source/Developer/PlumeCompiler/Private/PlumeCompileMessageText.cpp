#include <PlumeCompiler/PlumeCompileMessageCode.h>

#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <PlumeCompiler/PlumeCompileMessageFormat.h>

// 컴파일 메시지 문구다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절, 06.12.11 PU4e5).
// code마다 Loc 하나이고 원문은 영어 틀이다. UE에 같은 결함 문구가 있으면 그 문구를 따른다.
namespace rocks {

namespace {

// 문구 틀의 subject 자리다.
constexpr StringView CompileMessageNameArgument = "{Name}";
// {Detail}이 있는 틀은 {Name}도 함께 가진다(ScriptDeprecated 밖 — InvalidSimStageLoop).
constexpr StringView CompileMessageDetailArgument = "{Detail}";
// {Suggestion}이 있는 틀은 {Name}·{Detail}도 함께 가진다(ScriptDeprecated 밖 —
// ParameterCollectionParameterMissing).
constexpr StringView CompileMessageSuggestionArgument = "{Suggestion}";

// code의 문구다(키 Plume.Compile.<code>, 원문은 영어 틀 — ICU 서식이라 '{Name}'은 ''{Name}''로
// 쓴다). 모르는 code면 빈 값이다.
Optional<TextLiteral> CompileMessageLiteral(PlumeCompileMessageCode code) noexcept {
    switch (code) {
    case PlumeCompileMessageCode::UnsupportedRole:
        return Loc("Plume.Compile.UnsupportedRole",
                   "This script usage can't be compiled from a stage graph yet");
    case PlumeCompileMessageCode::UnsupportedTarget:
        return Loc("Plume.Compile.UnsupportedTarget", "This simulation target isn't supported yet");
    case PlumeCompileMessageCode::OutputNodeMissing:
        return Loc("Plume.Compile.OutputNodeMissing",
                   "The script has no output node for this stage");
    case PlumeCompileMessageCode::GraphCycle:
        return Loc("Plume.Compile.GraphCycle", "The graph contains a cycle");
    case PlumeCompileMessageCode::DisabledNodeUsed:
        return Loc("Plume.Compile.DisabledNodeUsed",
                   "A disabled node's output is used but the node can't pass it through");
    case PlumeCompileMessageCode::UnsupportedNode:
        return Loc("Plume.Compile.UnsupportedNode", "Node {Name} can't be compiled yet",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::UnsupportedType:
        return Loc("Plume.Compile.UnsupportedType", "Cannot handle type {Name}",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::UnsupportedFeature:
        return Loc("Plume.Compile.UnsupportedFeature", "{Name} isn't supported here yet",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidNodeProperties:
        return Loc("Plume.Compile.InvalidNodeProperties",
                   "The node's properties can't be read {Name}",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidPinValue:
        return Loc("Plume.Compile.InvalidPinValue", "The pin value doesn't match its type {Name}",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidReadNamespace:
        return Loc("Plume.Compile.InvalidReadNamespace",
                   "Variable {Name} is in a namespace that isn't valid for reading",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::ConstantTypeMismatch:
        return Loc("Plume.Compile.ConstantTypeMismatch",
                   "Variable {Name} is a system constant, but its type is different!",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::AttributeNotWritten:
        return Loc("Plume.Compile.AttributeNotWritten",
                   "Variable {Name} is read but no script writes it",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::ExternalConstantWrite:
        return Loc("Plume.Compile.ExternalConstantWrite",
                   "Variable {Name} is an external constant and can't be written",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidWriteNamespace:
        return Loc(
            "Plume.Compile.InvalidWriteNamespace",
            "Variable {Name} is in a namespace that isn't valid for writing in this stage; the "
            "write is ignored",
            {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                     "operation name."});
    case PlumeCompileMessageCode::EngineManagedWrite:
        return Loc("Plume.Compile.EngineManagedWrite",
                   "Variable {Name} is managed by the engine and can't be written",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::TypeMismatch:
        return Loc("Plume.Compile.TypeMismatch", "Variable {Name} is used with a different type",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::IncompatiblePinType:
        return Loc("Plume.Compile.IncompatiblePinType",
                   "A {Name} value can't be converted to this pin's type",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::UnresolvedConversion:
        return Loc("Plume.Compile.UnresolvedConversion",
                   "The conversion types can't be resolved. Connect both sides");
    case PlumeCompileMessageCode::InvalidComponent:
        return Loc("Plume.Compile.InvalidComponent",
                   "The conversion component {Name} doesn't exist",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::UnresolvedNumeric:
        return Loc(
            "Plume.Compile.UnresolvedNumeric",
            "A numeric pin was not resolved to a known type.  Numeric pins must be connected or "
            "must be converted to an explicitly typed pin in order to compile.");
    case PlumeCompileMessageCode::IncompatibleOperandTypes:
        return Loc("Plume.Compile.IncompatibleOperandTypes",
                   "The operand type {Name} doesn't match the other operands",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::StaticNotResolved:
        return Loc("Plume.Compile.StaticNotResolved",
                   "The static value can't be resolved at compile time");
    case PlumeCompileMessageCode::FloatNumericInput:
        return Loc("Plume.Compile.FloatNumericInput",
                   "The {Name} node cannot have float based numeric input pins.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::IntegerNumericInput:
        return Loc("Plume.Compile.IntegerNumericInput",
                   "The {Name} node cannot have integer based numeric input pins.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::ScriptNotFound:
        return Loc("Plume.Compile.ScriptNotFound",
                   "Function call missing FunctionScript and invalid signature ({Name})",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CallCycle:
        return Loc("Plume.Compile.CallCycle",
                   "Function call {Name} calls a script that is already being called",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CallInterfaceMismatch:
        return Loc("Plume.Compile.CallInterfaceMismatch",
                   "Function call is stale and needs to be refreshed.");
    case PlumeCompileMessageCode::StaticSwitchSetDirectly:
        return Loc(
            "Plume.Compile.StaticSwitchSetDirectly",
            "A switch node pin exists but is being set directly using Set node! Please use the "
            "stack UI to resolve the conflict. Output Pin: {Name}",
            {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                     "operation name."});
    case PlumeCompileMessageCode::RapidIterationType:
        return Loc(
            "Plume.Compile.RapidIterationType",
            "Variable: {Name} cannot be a RapidIterationParameter input node because it isn't "
            "a supported type",
            {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                     "operation name."});
    case PlumeCompileMessageCode::RapidIterationFunctionParameter:
        return Loc("Plume.Compile.RapidIterationFunctionParameter",
                   "Variable: {Name} cannot be a function parameter because it is a "
                   "RapidIterationParameter type.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::StaticSwitchOutOfRange:
        return Loc("Plume.Compile.StaticSwitchOutOfRange",
                   "The static switch value {Name} has no matching case; the nearest case is used",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PositionOperand:
        return Loc("Plume.Compile.PositionOperand",
                   "This operation cannot be used to for position types, as it would break large "
                   "world coordinates. To resolve this error, you can explicitly truncate the "
                   "position to vectors first.");
    case PlumeCompileMessageCode::AddPositions:
        return Loc("Plume.Compile.AddPositions",
                   "The add operation cannot be used to add two positions. If this is intended, "
                   "convert one or all of them to vectors first.");
    case PlumeCompileMessageCode::SubtractPositions:
        return Loc("Plume.Compile.SubtractPositions",
                   "The subtract operation cannot be used for more than two positions.");
    case PlumeCompileMessageCode::MultiplyAddPositions:
        return Loc("Plume.Compile.MultiplyAddPositions",
                   "The MultiplyAdd operation can only use positions for the addition, not the "
                   "multiplication part.");
    case PlumeCompileMessageCode::LerpPositions:
        return Loc("Plume.Compile.LerpPositions",
                   "The Lerp operation can only lerp between two positions, not between a "
                   "position and another type.");
    case PlumeCompileMessageCode::ClampPositions:
        return Loc("Plume.Compile.ClampPositions",
                   "The clamp operation can only clamp between positions, not between a "
                   "position and another type.");
    case PlumeCompileMessageCode::MinPositions:
        return Loc("Plume.Compile.MinPositions",
                   "The min operation cannot be used for a position and a non-position type.");
    case PlumeCompileMessageCode::MaxPositions:
        return Loc("Plume.Compile.MaxPositions",
                   "The max operation cannot be used for a position and a non-position type.");
    case PlumeCompileMessageCode::ComparePositions:
        return Loc("Plume.Compile.ComparePositions",
                   "The comparison operation cannot be used for a position and a non-position "
                   "type.");
    case PlumeCompileMessageCode::ScriptTooLarge:
        return Loc("Plume.Compile.ScriptTooLarge", "The script is too large for the VM ({Name})",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InternalError:
        return Loc("Plume.Compile.InternalError", "Internal compiler error in {Name}",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeSyntax:
        return Loc("Plume.Compile.CodeSyntax", "Plume code syntax error near ''{Name}''",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeUnsupported:
        return Loc("Plume.Compile.CodeUnsupported", "''{Name}'' is not supported in Plume code",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeExpressionStatement:
        return Loc("Plume.Compile.CodeExpressionStatement",
                   "The statement starting at ''{Name}'' is an expression, not an assignment or "
                   "declaration",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeTooDeep:
        return Loc("Plume.Compile.CodeTooDeep", "Plume code is nested too deeply at ''{Name}''",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeUnknownName:
        return Loc("Plume.Compile.CodeUnknownName", "Unknown name ''{Name}'' in Plume code",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeUnknownFunction:
        return Loc("Plume.Compile.CodeUnknownFunction", "Unknown function ''{Name}'' in Plume code",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeArgumentMismatch:
        return Loc("Plume.Compile.CodeArgumentMismatch",
                   "Function ''{Name}'' does not accept these arguments",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeTypeMismatch:
        return Loc("Plume.Compile.CodeTypeMismatch", "Plume code type mismatch at ''{Name}''",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeNotAssignable:
        return Loc("Plume.Compile.CodeNotAssignable", "''{Name}'' cannot be assigned",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeDuplicateName:
        return Loc("Plume.Compile.CodeDuplicateName", "''{Name}'' is already declared",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeLoopNotConstant:
        return Loc("Plume.Compile.CodeLoopNotConstant",
                   "Loop variable ''{Name}'' must have constant bounds",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeLoopLimit:
        return Loc("Plume.Compile.CodeLoopLimit",
                   "Loop unrolls {Name} iterations, more than the limit",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeUnknownParameterType:
        return Loc("Plume.Compile.CodeUnknownParameterType",
                   "Cannot determine the type of parameter ''{Name}''",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeMapWriteWithoutOutput:
        return Loc("Plume.Compile.CodeMapWriteWithoutOutput",
                   "''{Name}'' is written but the node has no parameter map output",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CodeGpuOnly:
        return Loc("Plume.Compile.CodeGpuOnly",
                   "Custom code node {Name} is GPU only and cannot run on the CPU",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CustomHlslDynamicInputMissingOutputs:
        return Loc("Plume.Compile.CustomHlslDynamicInputMissingOutputs",
                   "Custom hlsl dynamic input signature should have one and only one output.");
    case PlumeCompileMessageCode::CustomHlslDynamicInputMissingInputs:
        return Loc(
            "Plume.Compile.CustomHlslDynamicInputMissingInputs",
            "Custom hlsl dynamic input signature should have at least one input (a parameter "
            "map).");
    case PlumeCompileMessageCode::CodeImplicitTruncation:
        return Loc("Plume.Compile.CodeImplicitTruncation",
                   "Implicit truncation of vector type at ''{Name}''",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidEmitterName:
        return Loc("Plume.Compile.InvalidEmitterName", "Emitter name {Name} isn't valid",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateEmitter:
        return Loc("Plume.Compile.DuplicateEmitter",
                   "Emitter {Name} appears more than once in the system",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EmitterNotFound:
        return Loc("Plume.Compile.EmitterNotFound",
                   "Emitter node refers to an emitter that isn't in the system ({Name})",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateEmitterRef:
        return Loc("Plume.Compile.DuplicateEmitterRef",
                   "Emitter {Name} is placed more than once in the same system stage",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EmitterRefMissing:
        return Loc("Plume.Compile.EmitterRefMissing",
                   "Emitter {Name} has no emitter node in the system stage; the system graph needs "
                   "to be rebuilt",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateOutputNode:
        return Loc("Plume.Compile.DuplicateOutputNode",
                   "More than one output node has the role {Name}; only the first is compiled",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::StaticSwitchConstantUnresolved:
        return Loc("Plume.Compile.StaticSwitchConstantUnresolved",
                   "Unable to determine constant value {Name} for static switch",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PersistentIdsRequired:
        return Loc(
            "Plume.Compile.PersistentIdsRequired",
            "Before the Particles.ID parameter can be used, the 'Requires persistent IDs' "
            "option has to be activated in the emitter properties. Note that this comes with "
            "additional memory and CPU costs.");
    case PlumeCompileMessageCode::ParameterNotProvided:
        return Loc("Plume.Compile.ParameterNotProvided",
                   "Parameter {Name} is read but nothing provides its value; it will be zero",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EmitterStateNotWritten:
        return Loc("Plume.Compile.EmitterStateNotWritten",
                   "Emitter {Name} has no execution state written by the system; it will not run",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::SystemStateNotWritten:
        return Loc("Plume.Compile.SystemStateNotWritten",
                   "The system has no execution state written by its scripts; it will not run");
    case PlumeCompileMessageCode::LiveConstantTypeMismatch:
        return Loc("Plume.Compile.LiveConstantTypeMismatch",
                   "Value for {Name} has a different type than the compiled parameter; the default "
                   "value is used",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateParameter:
        return Loc("Plume.Compile.DuplicateParameter", "Parameter {Name} is given more than once",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::CannotFindBinding:
        return Loc("Plume.Compile.CannotFindBinding",
                   "A module input is bound to {Name}, but {Name} is not yet defined. Make sure "
                   "{Name} is defined prior to this module call.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidDefaultPinMapSource:
        return Loc("Plume.Compile.InvalidDefaultPinMapSource",
                   "Default found for {Name}, but the parameter map source for default pins needs "
                   "to be a Begin Defaults node, not a generic input node.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::BeginDefaultsOutsideDefault:
        return Loc(
            "Plume.Compile.BeginDefaultsOutsideDefault",
            "Cannot have a Begin Defaults node if you are not tracing a default value from a "
            "Get node.");
    case PlumeCompileMessageCode::DefaultPinLinkNotCustom:
        return Loc("Plume.Compile.DefaultPinLinkNotCustom",
                   "The default pin of {Name} is linked, but its default mode is not Custom. Set "
                   "the default mode to Custom to use the linked value.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DefaultPinLinkIgnored:
        return Loc("Plume.Compile.DefaultPinLinkIgnored",
                   "The default pin of {Name} is linked, but {Name} is never read from its default "
                   "here, so the link is not compiled.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::BeginDefaultsShared:
        return Loc("Plume.Compile.BeginDefaultsShared",
                   "The default of {Name} uses a Begin Defaults node that also serves another Get "
                   "node at a different point of the parameter map. Use a separate Begin Defaults "
                   "node for each Get node.",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::OutputTagNotConstant:
        return Loc("Plume.Compile.OutputTagNotConstant",
                   "Output Compile Tag must be connected to a constant or a uniform variable to "
                   "work! Ignoring the compile tag.");
    case PlumeCompileMessageCode::EventSourceDisabled:
        return Loc("Plume.Compile.EventSourceDisabled",
                   "Event handler {Name} reads from a disabled emitter and will receive no events",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EventNotFound:
        return Loc("Plume.Compile.EventNotFound",
                   "Event {Name} isn't written by the source emitter",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateEventWrite:
        return Loc("Plume.Compile.DuplicateEventWrite",
                   "Multiple writes to the same event {Name} in one script",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::InvalidEventUse:
        return Loc("Plume.Compile.InvalidEventUse",
                   "Event node {Name} can't be used in this script",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::DuplicateEventRead:
        return Loc("Plume.Compile.DuplicateEventRead",
                   "Only one Event Read node per event handler ({Name})",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EventLayoutMismatch:
        return Loc("Plume.Compile.EventLayoutMismatch",
                   "Event {Name} has different payload variables where it is written and read",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::EmitterOrderCycle:
        return Loc(
            "Plume.Compile.EmitterOrderCycle",
            "Emitter {Name} is part of a dependency cycle; dependencies inside the cycle are "
            "ignored for execution order",
            {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                     "operation name."});
    case PlumeCompileMessageCode::StaticVariableInconsistent:
        return Loc("Plume.Compile.StaticVariableInconsistent",
                   "Static variable {Name} is not set to a consistent value; make all values equal",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::ScriptDeprecated:
        return Loc("Plume.Compile.ScriptDeprecated",
                   "Function call \"{Name}\" is deprecated. No recommendation was provided.",
                   {.note = "Plume compile message. Name is the function call name."});
    case PlumeCompileMessageCode::GpuSimulationNotAvailable:
        return Loc("Plume.Compile.GpuSimulationNotAvailable",
                   "Emitter {Name} uses GPU simulation, which does not run yet; the emitter is "
                   "disabled at run time",
                   {.note = "Plume compile message. Name is the emitter name."});
    case PlumeCompileMessageCode::SimulationStagesNotSupportedOnCpu:
        return Loc("Plume.Compile.SimulationStagesNotSupportedOnCpu",
                   "Simulation stages are not supported on CPU; disable simulation stage {Name} or "
                   "use GPU simulation",
                   {.note = "Plume compile message. Name is the simulation stage name."});
    case PlumeCompileMessageCode::TooManySimulationStages:
        return Loc("Plume.Compile.TooManySimulationStages",
                   "Emitter {Name} has more than 100 enabled simulation stages",
                   {.note = "Plume compile message. Name is the emitter name."});
    case PlumeCompileMessageCode::IterationPortMissing:
        return Loc("Plume.Compile.IterationPortMissing",
                   "Simulation stage {Name} iterates over a data port, but no data port is bound",
                   {.note = "Plume compile message. Name is the simulation stage name."});
    case PlumeCompileMessageCode::IterationPortUnsupported:
        return Loc("Plume.Compile.IterationPortUnsupported",
                   "Data port {Name} can't be iterated by a simulation stage",
                   {.note = "Plume compile message. Name is the data port parameter name."});
    case PlumeCompileMessageCode::InvalidSimStageLoop:
        return Loc("Plume.Compile.InvalidSimStageLoop",
                   "Simulation stage loop starting at {Name} is invalid: {Detail}",
                   {.note = "Plume compile message. Name is the first stage name of the loop; "
                            "Detail is the reason in English."});
    case PlumeCompileMessageCode::StageStaticBindingNotFound:
        return Loc("Plume.Compile.StageStaticBindingNotFound",
                   "Simulation stage thread count is bound to static variable {Name}, which no "
                   "system or emitter script writes",
                   {.note = "Plume compile message. Name is the static variable name."});
    case PlumeCompileMessageCode::ParticleStateIterationInvalid:
        return Loc("Plume.Compile.ParticleStateIterationInvalid",
                   "Simulation stage {Name} can't use particle state iteration because it "
                   "doesn't update its particles in place",
                   {.note = "Plume compile message. Name is the simulation stage name."});
    case PlumeCompileMessageCode::ParticleStateAttributeMissing:
        return Loc("Plume.Compile.ParticleStateAttributeMissing",
                   "Particle state attribute {Name} is not an int attribute of this emitter",
                   {.note = "Plume compile message. Name is the particle attribute name."});
    case PlumeCompileMessageCode::ParameterCollectionNotFound:
        return Loc("Plume.Compile.ParameterCollectionNotFound",
                   "Parameter {Name} can't be read from a parameter collection: {Detail}",
                   {.note = "Plume compile message. Name is the NPC. parameter name; Detail is the "
                            "reason in English."});
    case PlumeCompileMessageCode::ParameterCollectionParameterMissing:
        return Loc("Plume.Compile.ParameterCollectionParameterMissing",
                   "Parameter named {Name} of type {Suggestion} was not found in parameter "
                   "collection {Detail}",
                   {.note =
                        "Plume compile message. Name is the NPC. parameter name, Suggestion its "
                        "type name and Detail the collection namespace."});
    case PlumeCompileMessageCode::StaticVariableScriptsDiffer:
        return Loc("Plume.Compile.StaticVariableScriptsDiffer",
                   "Static variable {Name} has different values in system spawn and system update; "
                   "the system update value is used",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortTypeUnknown:
        return Loc("Plume.Compile.PortTypeUnknown",
                   "Port type {Name} is not a registered data port type",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortFunctionUnknown:
        return Loc("Plume.Compile.PortFunctionUnknown",
                   "Port function {Name} does not exist on this port type",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortFunctionVersionMismatch:
        return Loc("Plume.Compile.PortFunctionVersionMismatch",
                   "Port function {Name} is out of date; upgrade the call before compiling",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortFunctionVersionNewer:
        return Loc("Plume.Compile.PortFunctionVersionNewer",
                   "Port function {Name} was made by a newer version of the port; this engine "
                   "cannot compile it",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortFunctionTargetUnsupported:
        return Loc("Plume.Compile.PortFunctionTargetUnsupported",
                   "Port function {Name} is not available on this simulation target",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortFunctionRoleUnsupported:
        return Loc("Plume.Compile.PortFunctionRoleUnsupported",
                   "Port function {Name} cannot be called in this script stage",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortSpecifierInvalid:
        return Loc("Plume.Compile.PortSpecifierInvalid",
                   "Port function specifier {Name} is unknown or set more than once",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortCallUnbound:
        return Loc("Plume.Compile.PortCallUnbound",
                   "Port function call pin {Name} is not connected to a port",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortValueMissing:
        return Loc("Plume.Compile.PortValueMissing",
                   "No port value is available for {Name}; connect or write a port before using it",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortParameterUnbound:
        return Loc("Plume.Compile.PortParameterUnbound",
                   "Port parameter {Name} is not declared by the system",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortParameterUnwritten:
        return Loc("Plume.Compile.PortParameterUnwritten",
                   "Port parameter {Name} is read but nothing writes it",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortParameterAssignedTwice:
        return Loc("Plume.Compile.PortParameterAssignedTwice",
                   "Port parameter {Name} is given two different port values",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortParameterBindingCycle:
        return Loc("Plume.Compile.PortParameterBindingCycle",
                   "Port parameter {Name} is part of a binding cycle",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortUserParameterNotAllowed:
        return Loc("Plume.Compile.PortUserParameterNotAllowed",
                   "User parameter {Name} has a port type that cannot be a user parameter",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortNamespaceNotAllowed:
        return Loc("Plume.Compile.PortNamespaceNotAllowed",
                   "Port parameter {Name} has a port type that cannot be in the System namespace",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    case PlumeCompileMessageCode::PortCompileTagPrefixMissing:
        return Loc("Plume.Compile.PortCompileTagPrefixMissing",
                   "Port function {Name} needs a non-empty Identifier to name its compile tags",
                   {.note = "Plume compile message. Name is the variable, type, node, emitter or "
                            "operation name."});
    }

    return Optional<TextLiteral>();
}

} // namespace

StringView PlumeCompileMessageText(PlumeCompileMessageCode code) noexcept {
    const Optional<TextLiteral> literal = CompileMessageLiteral(code);
    return literal.HasValue() ? literal->Source() : StringView();
}

namespace {

// 폐기 호출 문구 틀이다(UE GetFormattedDeprecationMessage의 넷 — 이유·추천 유무, 09.21.14절
// PUD393). 이유·추천이 모두 없으면 code 문구다.
TextLiteral ScriptDeprecatedLiteral(const PlumeCompileMessage& message) noexcept {
    if (!message.detail.IsEmpty() && !message.suggestion.IsEmpty()) {
        return Loc("Plume.Compile.ScriptDeprecatedReasonAndRecommendation",
                   "Function call \"{Name}\" is deprecated. Reason:\n{Detail}.\nPlease use "
                   "{Suggestion} instead.",
                   {.note = "Plume compile message. Name is the function call name, Detail the "
                            "deprecation reason and Suggestion the recommended script path."});
    }

    if (!message.suggestion.IsEmpty()) {
        return Loc("Plume.Compile.ScriptDeprecatedRecommendation",
                   "Function call \"{Name}\" is deprecated. Please use {Suggestion} instead.",
                   {.note = "Plume compile message. Name is the function call name and Suggestion "
                            "the recommended script path."});
    }

    if (!message.detail.IsEmpty()) {
        return Loc("Plume.Compile.ScriptDeprecatedReason",
                   "Function call \"{Name}\" is deprecated. Reason:\n{Detail}",
                   {.note = "Plume compile message. Name is the function call name and Detail the "
                            "deprecation reason."});
    }

    return *CompileMessageLiteral(message.code);
}

// 폐기 호출 문구를 채운다. 고른 틀에 있는 인자만 넘긴다(Localization은 쓰이지 않는 인자를
// 오류로 본다).
Text FormatScriptDeprecated(const TextLiteral& literal,
                            const PlumeCompileMessage& message) noexcept {
    const Text name = Text::FromValue(message.subject.View());
    const bool hasDetail = !message.detail.IsEmpty();
    const bool hasSuggestion = !message.suggestion.IsEmpty();
    if (hasDetail && hasSuggestion) {
        return literal.Format({{"Name", name},
                               {"Detail", Text::FromValue(message.detail.View())},
                               {"Suggestion", Text::FromValue(message.suggestion.View())}});
    }

    if (hasSuggestion) {
        return literal.Format(
            {{"Name", name}, {"Suggestion", Text::FromValue(message.suggestion.View())}});
    }

    if (hasDetail) {
        return literal.Format({{"Name", name}, {"Detail", Text::FromValue(message.detail.View())}});
    }

    return literal.Format({{"Name", name}});
}

// message의 문구 틀이다(ScriptDeprecated는 이유·추천 유무로 고른다).
Optional<TextLiteral> MessageLiteral(const PlumeCompileMessage& message) noexcept {
    if (message.code == PlumeCompileMessageCode::ScriptDeprecated) {
        return ScriptDeprecatedLiteral(message);
    }

    return CompileMessageLiteral(message.code);
}

} // namespace

StringView PlumeCompileMessageSourceText(const PlumeCompileMessage& message) noexcept {
    const Optional<TextLiteral> literal = MessageLiteral(message);
    return literal.HasValue() ? literal->Source() : StringView();
}

Text FormatPlumeCompileMessage(const PlumeCompileMessage& message) noexcept {
    const Optional<TextLiteral> literal = MessageLiteral(message);
    if (!literal.HasValue()) {
        return Text();
    }

    if (message.code == PlumeCompileMessageCode::ScriptDeprecated) {
        return FormatScriptDeprecated(*literal, message);
    }

    if (literal->Source().Contains(CompileMessageSuggestionArgument,
                                   StringComparison::CaseSensitive)) {
        return literal->Format({{"Name", Text::FromValue(message.subject.View())},
                                {"Detail", Text::FromValue(message.detail.View())},
                                {"Suggestion", Text::FromValue(message.suggestion.View())}});
    }

    if (literal->Source().Contains(CompileMessageDetailArgument, StringComparison::CaseSensitive)) {
        return literal->Format({{"Name", Text::FromValue(message.subject.View())},
                                {"Detail", Text::FromValue(message.detail.View())}});
    }

    if (literal->Source().Contains(CompileMessageNameArgument, StringComparison::CaseSensitive)) {
        return literal->Format({{"Name", Text::FromValue(message.subject.View())}});
    }

    return *literal;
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
    case PlumeCompileMessageCode::DefaultPinLinkIgnored:
    case PlumeCompileMessageCode::EventSourceDisabled:
    case PlumeCompileMessageCode::EmitterOrderCycle:
    case PlumeCompileMessageCode::StaticVariableScriptsDiffer:
    case PlumeCompileMessageCode::ScriptDeprecated:
    case PlumeCompileMessageCode::GpuSimulationNotAvailable:
        return PlumeCompileSeverity::Warning;
    case PlumeCompileMessageCode::OutputTagNotConstant:
        return PlumeCompileSeverity::Display;
    default:
        break;
    }

    return PlumeCompileSeverity::Error;
}

} // namespace rocks
