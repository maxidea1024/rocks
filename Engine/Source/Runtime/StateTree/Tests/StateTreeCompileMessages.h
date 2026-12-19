#pragma once

// StateTree 컴파일 진단 문구다(Docs/Design/StateTree 3.7절 — 시험이 로그 template으로 센다).
namespace rocks::state_tree_test {

inline constexpr const char* MissingRootTemplate = "State Tree ({Asset}) has a missing root state";
inline constexpr const char* MissingChildTemplate =
    "State Tree ({Asset}) state ({State}) has a missing child state";
inline constexpr const char* ReachedTwiceTemplate =
    "State Tree ({Asset}) state ({State}) is reached twice";
inline constexpr const char* TooManyStatesTemplate =
    "State Tree ({Asset}) has more than {Limit} states";
inline constexpr const char* TooDeepTemplate =
    "State Tree ({Asset}) state ({State}) exceeds the maximum depth of execution ({Limit})";
inline constexpr const char* NoRootTemplate = "State Tree ({Asset}) has no root state";
inline constexpr const char* UnsupportedTemplate =
    "State Tree ({Asset}) {Where} uses {Value}, which is not supported yet";
inline constexpr const char* MissingEvaluatorTemplate =
    "State Tree ({Asset}) has a missing evaluator";
inline constexpr const char* MissingGlobalTaskTemplate =
    "State Tree ({Asset}) has a missing global task";
inline constexpr const char* MissingTaskTemplate =
    "State Tree ({Asset}) state ({State}) has a missing task";
inline constexpr const char* MissingTransitionTemplate =
    "State Tree ({Asset}) state ({State}) has a missing transition";
inline constexpr const char* MissingConditionTemplate =
    "State Tree ({Asset}) state ({State}) has a missing condition";
inline constexpr const char* GlobalTasksLimitTemplate =
    "State Tree ({Asset}) exceeds the maximum number of global tasks ({Limit})";
inline constexpr const char* TasksLimitTemplate =
    "State Tree ({Asset}) state ({State}) exceeds the maximum number of tasks ({Limit})";
inline constexpr const char* CompletionBitsTemplate =
    "State Tree ({Asset}) {Where} needs more than {Limit} completion bits";
inline constexpr const char* NodeTwiceTemplate = "State Tree ({Asset}) node ({Node}) is used twice";
inline constexpr const char* TransitionTwiceTemplate =
    "State Tree ({Asset}) transition ({Transition}) is used twice";
inline constexpr const char* CantCreateTemplate =
    "State Tree ({Asset}) node ({Node}) can't be created: {Error}";
inline constexpr const char* OtherKindTemplate =
    "State Tree ({Asset}) node ({Node}) created a runtime node of another kind";
inline constexpr const char* CantCopyTemplate =
    "State Tree ({Asset}) node ({Node}) instance data type {Type} can't be copied";
inline constexpr const char* EmptyIdTemplate =
    "State Tree ({Asset}) {Kind} ({Name}) has an empty id";
inline constexpr const char* IdTwiceTemplate =
    "State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice";
inline constexpr const char* DelayIgnoredTemplate =
    "State Tree ({Asset}) {Where}: Transition to '{Target}' with delay will be ignored during "
    "state selection.";
inline constexpr const char* CompletionNoneTemplate =
    "State Tree ({Asset}) {Where}: State completion transition to '{Target}' must have "
    "transition to valid state, 'None' not accepted.";
inline constexpr const char* ResolveFailedTemplate =
    "State Tree ({Asset}) {Where}: Failed to resolve transition to state '{Target}'.";
inline constexpr const char* NotSelectableTemplate =
    "State Tree ({Asset}) {Where}: The target State '{Target}' is not selectable, it's selection "
    "behavior is set to None.";
inline constexpr const char* DifferentSubtreeTemplate =
    "State Tree ({Asset}) {Where}: Target state '{Target}' is in different subtree. Verify that "
    "this is intentional.";
inline constexpr const char* NoParentTemplate =
    "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no selectable parent "
    "state.";
inline constexpr const char* NoNextTemplate =
    "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no selectable next "
    "state.";
inline constexpr const char* NoNextParentTemplate =
    "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no selectable next state "
    "for the parent state.";
inline constexpr const char* CopyOperandTemplate =
    "State Tree ({Asset}) condition ({Node}) uses the Copy operand";
inline constexpr const char* MultiplyOperandTemplate =
    "State Tree ({Asset}) condition ({Node}) uses the Multiply operand";
inline constexpr const char* NodeNameUnreadableTemplate =
    "State Tree ({Asset}) node name can't be read ({Code})";

// 스키마·문맥 data·외부 data(6장 — SR2a)다.
inline constexpr const char* NoSchemaTemplate = "State Tree ({Asset}) has no schema";
inline constexpr const char* NodeNotAllowedTemplate =
    "State Tree ({Asset}) node ({Node}) type {Type} is not allowed by the schema";
inline constexpr const char* StateTypeRestrictedTemplate =
    "State Tree ({Asset}) state ({State}): The State '{StateName}' has a restricted type for the "
    "schema.";
inline constexpr const char* SelectionRestrictedTemplate =
    "State Tree ({Asset}) state ({State}): The State '{StateName}' has a restricted selection "
    "behavior "
    "for the schema.";
inline constexpr const char* ContextEmptyNameTemplate =
    "State Tree ({Asset}) context data has an empty name";
inline constexpr const char* ContextNameTwiceTemplate =
    "State Tree ({Asset}) context data name {Name} is used twice";
inline constexpr const char* ContextNoTypeTemplate =
    "State Tree ({Asset}) context data ({Name}) has no type";
inline constexpr const char* ContextNotRegisteredTemplate =
    "State Tree ({Asset}) context data ({Name}) type {Type} is not registered";
inline constexpr const char* ContextKindTemplate =
    "State Tree ({Asset}) context data ({Name}) type {Type} is not a class, interface or struct";
inline constexpr const char* DataLimitTemplate =
    "State Tree ({Asset}) has more than {Limit} context and external data";
inline constexpr const char* ExternalNotRegisteredTemplate =
    "State Tree ({Asset}) external data type {Type} is not registered";
inline constexpr const char* ExternalKindTemplate =
    "State Tree ({Asset}) external data type {Type} is not a class, interface or struct";
inline constexpr const char* ExternalNotAllowedTemplate =
    "State Tree ({Asset}) External data of type '{Type}' used by current node is not allowed by "
    "schema '{Schema}' (i.e. rejected by IsExternalItemAllowed)";
inline constexpr const char* NodeUnresolvedTemplate =
    "State Tree ({Asset}) node ({Node}) failed to resolve its references";
inline constexpr const char* SchemaUnresolvedTemplate =
    "State Tree ({Asset}) schema failed to resolve its references";
inline constexpr const char* ContextMissingTemplate =
    "State Tree ({Tree}) context data '{Name}' is missing or has an incompatible type";
inline constexpr const char* CollectFailedTemplate =
    "{Function}: Failed to collect external data ({Tree})";
inline constexpr const char* NoCollectorTemplate =
    "The StateTree asset has external data, expecting CollectExternalData delegate to be "
    "provided.";
inline constexpr const char* CollectorWhileUpdatingTemplate =
    "SetExternalDataCollector can't be called while the tree is updating ({Tree})";
inline constexpr const char* CollectingReentryTemplate =
    "State Tree ({Asset}) can't be updated while collecting external data";
inline constexpr const char* SchemaMismatchTemplate =
    "State Tree ({Tree}) can't share the context data of '{Parent}': their schemas don't match";
inline constexpr const char* DescriptionsMismatchTemplate =
    "State Tree ({Tree}) can't share the context data of '{Parent}': their context data "
    "descriptions don't match";

} // namespace rocks::state_tree_test
