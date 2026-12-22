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
    "State Tree ({Asset}) node ({Node}) {Data} type {Type} can't be copied";
inline constexpr const char* BoundRuntimeDataTemplate =
    "State Tree ({Asset}) node ({Node}) execution runtime data type {Type} can't have a property "
    "reference or a delegate";
inline constexpr const char* EmptyIdTemplate =
    "State Tree ({Asset}) {Kind} ({Name}) has an empty id";
inline constexpr const char* IdTwiceTemplate =
    "State Tree ({Asset}) {Kind} ({Name}) id {Id} is used twice";
inline constexpr const char* DelayIgnoredTemplate =
    "State Tree ({Asset}) {Where}: Transition to '{Target}' with delay will be ignored during "
    "state selection.";
inline constexpr const char* DelayRangeTemplate =
    "State Tree ({Asset}) {Where}: transition delay must be between 0 and 655.35 seconds";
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
inline constexpr const char* SubtreeTargetTemplate =
    "State Tree ({Asset}) {Where}: Transitioning directly to a Subtree State '{Target}' is not "
    "recommended, as it may have unexpected results. Subtree States should be used with Linked "
    "States instead.";
inline constexpr const char* LinkedChildrenTemplate =
    "State Tree ({Asset}) state ({State}) is linked and can't have child states, they are ignored";
inline constexpr const char* LinkUnresolvedTemplate =
    "State Tree ({Asset}) state ({State}): Failed to resolve linked subtree '{Target}'";
inline constexpr const char* LinkNotSubtreeTemplate =
    "State Tree ({Asset}) state ({State}) is linked to '{Target}', which is not a subtree";
inline constexpr const char* LinkLoopTemplate =
    "State Tree ({Asset}) state ({State}) is linked to its parent subtree '{Target}', which would "
    "create an infinite loop";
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
inline constexpr const char* ConsiderationCopyTemplate =
    "State Tree ({Asset}) consideration ({Node}) uses the Copy operand";
inline constexpr const char* MissingConsiderationTemplate =
    "State Tree ({Asset}) state ({State}) has a missing consideration";
inline constexpr const char* ConsiderationsLimitTemplate =
    "State Tree ({Asset}) state ({State}) has more than {Limit} considerations";
inline constexpr const char* ConsiderationsUnusedTemplate =
    "State Tree ({Asset}) state ({State}): considerations have no effect because the parent does "
    "not select children by utility";
inline constexpr const char* WeightTemplate =
    "State Tree ({Asset}) state ({State}): weight {Value} has to be finite and not negative";
inline constexpr const char* OwnStateSourceTemplate =
    "State Tree ({Asset}) state ({State}) consideration ({Node}) reads {Source} of its own state, "
    "which is available only while the state is active";
inline constexpr const char* MissingFunctionTemplate =
    "State Tree ({Asset}) has a missing property function";
inline constexpr const char* FunctionUnusedTemplate =
    "State Tree ({Asset}) property function ({Name}) is not used";
inline constexpr const char* FunctionTargetsTemplate =
    "State Tree ({Asset}) property function ({Name}) is used by more than one binding target";
inline constexpr const char* FunctionLoopTemplate =
    "State Tree ({Asset}) property function ({Name}) uses its own result";
inline constexpr const char* FunctionsLimitTemplate =
    "State Tree ({Asset}) property function ({Name}) exceeds the limit of {Limit} functions for "
    "one binding target";
inline constexpr const char* FunctionInputOnlyTemplate =
    "State Tree ({Asset}) {Owner}: property function ({Function}) can only be bound to a copied "
    "input";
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

// property binding 진단이다(Docs/Design/StateTree 7.4–7.7절).
inline constexpr const char* BindingTargetNotFoundTemplate =
    "State Tree ({Asset}) binding target ({Id}) not found";
inline constexpr const char* BindingTargetNoDataTemplate =
    "State Tree ({Asset}) binding target ({Id}) has no data";
inline constexpr const char* BindingTargetGlobalTemplate =
    "State Tree ({Asset}) binding target ({Id}) is the global parameters, which can not be bound";
inline constexpr const char* BoundTwiceTemplate =
    "State Tree ({Asset}) {Owner}: property {Path} is bound twice";
inline constexpr const char* BoundDirectlyTemplate =
    "State Tree ({Asset}) {Owner}: target struct can not be bound directly";
inline constexpr const char* SourceNotUpdatedTemplate =
    "State Tree ({Asset}) {Owner}: property {Target} cannot be bound to {Source} because the "
    "binding source is not updated before the {Kind}";
inline constexpr const char* ObjectMembersTemplate =
    "State Tree ({Asset}) {Owner}: binding into object members is not supported yet "
    "({Source})";
inline constexpr const char* OutputOnEvaluationTemplate =
    "State Tree ({Asset}) {Owner}: output binding on {Kind} is not supported";
inline constexpr const char* OutputToObjectTemplate =
    "State Tree ({Asset}) {Owner}: output property {Target} cannot be bound to object "
    "{Source}";
inline constexpr const char* ObjectToSoftTemplate =
    "State Tree ({Asset}) {Owner}: binding object {Source} to the soft reference {Target} is "
    "not supported yet";
inline constexpr const char* IncompatibleTemplate =
    "State Tree ({Asset}) {Owner}: cannot copy properties between {Source} and {Target}, "
    "properties are incompatible";
inline constexpr const char* CantBeCopiedTemplate =
    "State Tree ({Asset}) {Owner}: property {Path} can't be copied";
inline constexpr const char* SourceNotFoundTemplate =
    "State Tree ({Asset}) {Owner}: could not find binding source ({Id})";
inline constexpr const char* SourceNoDataTemplate =
    "State Tree ({Asset}) {Owner}: binding source ({Id}) has no data";
inline constexpr const char* PathTooLongTemplate =
    "State Tree ({Asset}) {Owner}: failed to resolve binding path of {Count} segments: "
    "{Reason}";
inline constexpr const char* NegativeIndexTemplate =
    "State Tree ({Asset}) {Owner}: failed to resolve binding path: array index {Index} is "
    "negative";
inline constexpr const char* PathFailedTemplate =
    "State Tree ({Asset}) {Owner}: failed to resolve binding path {Path}: {Reason}";
inline constexpr const char* BagOutdatedTemplate =
    "State Tree ({Asset}) {Owner}: property bag in binding path {Path} has an outdated layout";
inline constexpr const char* InputExpectedTemplate =
    "State Tree ({Asset}): input property '{Property}' on {Node} is expected to have a binding";
inline constexpr const char* ContextTypeTemplate =
    "State Tree ({Asset}): the type of context property '{Property}' on {Node} is expected to be "
    "object reference or struct";
inline constexpr const char* ContextNotFoundTemplate =
    "State Tree ({Asset}): could not find matching context data for context property "
    "'{Property}' on '{Node}'. Property must have manual binding";

// event 진단이다(Docs/Design/StateTree 9.3·9.4절).
inline constexpr const char* EventNotSetTemplate =
    "State Tree ({Asset}) {Where}: event is marked as required, but isn't set up";
inline constexpr const char* TransitionEventNotSetTemplate =
    "State Tree ({Asset}) {Where}: On Event transition requires at least tag or payload to be set "
    "up";
inline constexpr const char* EventPayloadTypeTemplate =
    "State Tree ({Asset}) {Where}: event payload type ({Id}) is not a registered struct";
inline constexpr const char* EventsIncompatibleTemplate =
    "State Tree ({Asset}) {Where}: On Event transition to '{Target}' will never succeed as "
    "transition and state required events are incompatible";
inline constexpr const char* EventPayloadUnknownTemplate =
    "State Tree ({Asset}) {Owner}: event payload of {Source} is not known to be {Type}";
inline constexpr const char* OutputToEventTemplate =
    "State Tree ({Asset}) {Owner}: output binding can not write to event {Source}";

// property ref 진단이다(Docs/Design/StateTree 8.7절).
inline constexpr const char* ReferenceSourceTemplate =
    "State Tree ({Asset}) {Owner}: property {Target} cannot reference {Source}, it is not an "
    "output, a parameter or an event";
inline constexpr const char* ReferenceTypeTemplate =
    "State Tree ({Asset}) {Owner}: property {Target} cannot reference {Source}, types are "
    "incompatible";
inline constexpr const char* ReferenceExpectedTemplate =
    "State Tree ({Asset}) {Owner}: property reference {Path} is expected to have a binding";
inline constexpr const char* ReferenceUsageTemplate =
    "State Tree ({Asset}) {Owner}: property reference {Path} can not have a binding usage";
inline constexpr const char* ReferenceNotInDefaultTemplate =
    "State Tree ({Asset}) {Owner}: property reference {Path} is not in the default value";
inline constexpr const char* ReferenceNoTypeTemplate =
    "State Tree ({Asset}) {Owner}: property reference {Path} has no type";
inline constexpr const char* ReferenceNotBoundTemplate =
    "State Tree ({Asset}) {Owner}: referenced {Source} is not bound";
inline constexpr const char* ReferenceInParametersTemplate =
    "State Tree ({Asset}) {Owner}: property reference in parameters or an event is not supported "
    "yet";
inline constexpr const char* ParameterReferencePlaceTemplate =
    "State Tree ({Asset}) {Owner}: parameter reference {Path} can only be used in parameters";
inline constexpr const char* OutputToReferenceTemplate =
    "State Tree ({Asset}) {Owner}: output binding can not write to property reference {Source}";
inline constexpr const char* DelegateSourceTemplate =
    "State Tree ({Asset}) {Owner}: delegate listener {Target} cannot listen to {Source}, it is not "
    "a delegate dispatcher";
inline constexpr const char* DelegateListenerPlaceTemplate =
    "State Tree ({Asset}) {Owner}: delegate listener {Target} must be on a task or an evaluator";
inline constexpr const char* DelegateCompletionTemplate =
    "State Tree ({Asset}) {Owner}: task completion binding needs a task with an empty source path "
    "and a delegate listener";
inline constexpr const char* DelegateCopyTemplate =
    "State Tree ({Asset}) {Owner}: delegate {Path} can only be bound between a dispatcher and a "
    "listener";
inline constexpr const char* DelegateUsageTemplate =
    "State Tree ({Asset}) {Owner}: delegate listener {Path} can only have the input binding usage";
inline constexpr const char* DelegateNotInDefaultTemplate =
    "State Tree ({Asset}) {Owner}: delegate {Path} is not in the default value";
inline constexpr const char* DelegateTransitionTemplate =
    "State Tree ({Asset}) {Where}: On Delegate transition requires to be bound to some delegate "
    "dispatcher";
inline constexpr const char* DelegateTransitionPathTemplate =
    "State Tree ({Asset}) {Where}: only the delegate listener of a transition can be bound";

// 연결 상태의 매개변수 진단이다(Docs/Design/StateTree 10.9절, SR4c2a).
inline constexpr const char* ParameterOverrideTemplate =
    "State Tree ({Asset}) {Where} parameter override {Id} does not match {Kind} '{Target}'. The "
    "default value is used";
inline constexpr const char* ParameterOverrideReferenceTemplate =
    "State Tree ({Asset}) {Where} parameter override {Id} holds a property reference. The "
    "default value of {Kind} '{Target}' is used";
inline constexpr const char* SubtreeParametersBoundTemplate =
    "State Tree ({Asset}) state ({State}) parameters: subtree parameters can't be bound, the "
    "linked state provides them";

// 다른 에셋을 부르는 상태의 진단이다(Docs/Design/StateTree 10.10절, SR4d1b).
inline constexpr const char* GlobalReferenceCopyTemplate =
    "State Tree ({Asset}) {Owner}: global parameter {Source} holds a property reference and can't "
    "be copied";
inline constexpr const char* NoLinkedAssetBoundTemplate =
    "State Tree ({Asset}) state ({State}) has no linked asset and can't be overridden because its "
    "parameters have bindings, it can never be entered";
inline constexpr const char* NoLinkedAssetTemplate =
    "State Tree ({Asset}) state ({State}) has no linked asset and no tag to override it, it can "
    "never be entered";
inline constexpr const char* NodeReferenceOverrideTemplate =
    "State Tree ({Asset}) {Where} parameter override {Id} is a property reference, which a node "
    "can't set. The default value of {Kind} '{Target}' is used";
inline constexpr const char* LinkedToOwnAssetTemplate =
    "State Tree ({Asset}) {Where} is linked to its own asset, which would create an infinite loop";
inline constexpr const char* LinkedAssetNoSchemaTemplate =
    "State Tree ({Asset}) {Where}: linked asset '{Target}' has no schema";
inline constexpr const char* LinkedAssetSchemaTemplate =
    "State Tree ({Asset}) {Where}: linked asset '{Target}' has schema {TargetSchema}, "
    "expected {Schema}";

} // namespace rocks::state_tree_test
