#include "InteractionScriptTestSupport.h"

#include "InteractionScriptSession.h"

#include <GameplayInteractions/InteractionAbortReason.generated.h>
#include <SmartObjects/SmartObjectChangeReason.generated.h>
#include <SmartObjects/SmartObjectClaimPriority.generated.h>
#include <SmartObjects/SmartObjectEntranceSelection.generated.h>
#include <SmartObjects/SmartObjectLocationType.generated.h>
#include <SmartObjects/SmartObjectSlotState.generated.h>

namespace rocks::interaction_test {

namespace {

// Smart Object를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView InteractionScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "AiController", "id": @{AiController}, "kind": "object", "base": "Actor" },
{ "name": "BlackboardComponent", "id": @{BlackboardComponent}, "kind": "object" },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "SmartObjectBehaviorDefinition", "id": @{SmartObjectBehaviorDefinition}, "kind": "object" },
{ "name": "SmartObjectChangeReason", "id": @{SmartObjectChangeReason}, "kind": "enum", "cases": [ "Event", "TagAdded", "TagRemoved", "SlotClaimed", "SlotOccupied", "SlotReleased", "SlotEnabled", "SlotDisabled", "ObjectEnabled", "ObjectDisabled", "ComponentBound", "ComponentUnbound" ] },
{ "name": "SmartObjectClaimHandle", "id": @{SmartObjectClaimHandle}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Slot", "id": @{SmartObjectClaimHandle.slot}, "type": "SmartObjectSlotHandle" } ] },
{ "name": "SmartObjectClaimPriority", "id": @{SmartObjectClaimPriority}, "kind": "enum", "cases": [ "None", "Low", "BelowNormal", "Normal", "AboveNormal", "High" ] },
{ "name": "SmartObjectComponent", "id": @{SmartObjectComponent}, "kind": "object", "events": [
  { "name": "OnSmartObjectEvent", "id": @{SmartObjectComponent.onSmartObjectEvent}, "parameters": [ { "name": "change", "type": "SmartObjectEvent" }, { "name": "interactor", "type": "Actor?" } ] } ] },
{ "name": "SmartObjectEntranceHandle", "id": @{SmartObjectEntranceHandle}, "kind": "struct", "constructible": false },
{ "name": "SmartObjectEntranceSelection", "id": @{SmartObjectEntranceSelection}, "kind": "enum", "cases": [ "First", "NearestToSearchLocation" ] },
{ "name": "SmartObjectEvent", "id": @{SmartObjectEvent}, "kind": "struct", "constructible": false, "fields": [
  { "name": "SmartObject", "id": @{SmartObjectEvent.object}, "type": "SmartObjectHandle" },
  { "name": "Slot", "id": @{SmartObjectEvent.slot}, "type": "SmartObjectSlotHandle" },
  { "name": "Reason", "id": @{SmartObjectEvent.reason}, "type": "SmartObjectChangeReason" },
  { "name": "EventTag", "id": @{SmartObjectEvent.tag}, "type": "Tag?" } ] },
{ "name": "SmartObjectHandle", "id": @{SmartObjectHandle}, "kind": "struct", "constructible": false },
{ "name": "SmartObjectLocationType", "id": @{SmartObjectLocationType}, "kind": "enum", "cases": [ "Entry", "Exit" ] },
{ "name": "SmartObjectSlotHandle", "id": @{SmartObjectSlotHandle}, "kind": "struct", "constructible": false, "fields": [
  { "name": "SmartObject", "id": @{SmartObjectSlotHandle.object}, "type": "SmartObjectHandle" } ] },
{ "name": "SmartObjectSlotState", "id": @{SmartObjectSlotState}, "kind": "enum", "cases": [ "Free", "Claimed", "Occupied" ] },
{ "name": "InteractionAbortReason", "id": @{InteractionAbortReason}, "kind": "enum", "cases": [ "None", "External", "SlotInvalidated" ] },
{ "name": "SmartObjectEntrance", "id": @{SmartObjectEntrance}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Location", "id": @{SmartObjectEntrance.location}, "type": "vec3" },
  { "name": "Rotation", "id": @{SmartObjectEntrance.rotation}, "type": "Rotator" },
  { "name": "Tags", "id": @{SmartObjectEntrance.tags}, "type": "TagSet" },
  { "name": "Entrance", "id": @{SmartObjectEntrance.entrance}, "type": "SmartObjectEntranceHandle" } ] },
{ "name": "SmartObjectScriptCondition", "id": @{SmartObjectScriptCondition}, "kind": "object", "scriptExtensible": true, "worldAccess": true, "functions": [
  { "name": "ReceiveIsMet", "id": @{SmartObjectScriptCondition:ReceiveIsMet}, "overridable": true, "parameters": [ { "name": "user", "type": "Actor?" }, { "name": "object", "type": "SmartObjectHandle" }, { "name": "slot", "type": "SmartObjectSlotHandle" } ], "returns": "Result<bool>" } ] },
{ "name": "SmartObjectSearch", "id": @{SmartObjectSearch}, "kind": "struct", "fields": [
  { "name": "UserTags", "id": @{SmartObjectSearch.userTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "AnyActivityTags", "id": @{SmartObjectSearch.anyActivityTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "AllActivityTags", "id": @{SmartObjectSearch.allActivityTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "NoActivityTags", "id": @{SmartObjectSearch.noActivityTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "Behavior", "id": @{SmartObjectSearch.behavior}, "type": "Class<SmartObjectBehaviorDefinition>?", "access": "readWrite" },
  { "name": "ClaimPriority", "id": @{SmartObjectSearch.claimPriority}, "type": "SmartObjectClaimPriority", "access": "readWrite" },
  { "name": "EvaluateConditions", "id": @{SmartObjectSearch.evaluateConditions}, "type": "bool", "access": "readWrite" },
  { "name": "IncludeClaimedSlots", "id": @{SmartObjectSearch.includeClaimedSlots}, "type": "bool", "access": "readWrite" },
  { "name": "IncludeDisabledSlots", "id": @{SmartObjectSearch.includeDisabledSlots}, "type": "bool", "access": "readWrite" } ] },
{ "name": "SmartObjectSystem", "id": @{SmartObjectSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "Find", "id": @{SmartObjectSystem:Find}, "parameters": [ { "name": "search", "type": "SmartObjectSearch" }, { "name": "center", "type": "vec3" }, { "name": "extent", "type": "vec3" }, { "name": "user", "type": "Actor?" } ], "returns": "Array<SmartObjectSlotHandle>" },
  { "name": "FindInActors", "id": @{SmartObjectSystem:FindInActors}, "parameters": [ { "name": "search", "type": "SmartObjectSearch" }, { "name": "actors", "type": "Array<Actor>" }, { "name": "user", "type": "Actor?" } ], "returns": "Array<SmartObjectSlotHandle>" },
  { "name": "IsSameObject", "id": @{SmartObjectSystem:IsSameObject}, "parameters": [ { "name": "a", "type": "SmartObjectHandle" }, { "name": "b", "type": "SmartObjectHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsSameSlot", "id": @{SmartObjectSystem:IsSameSlot}, "parameters": [ { "name": "a", "type": "SmartObjectSlotHandle" }, { "name": "b", "type": "SmartObjectSlotHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsObjectValid", "id": @{SmartObjectSystem:IsObjectValid}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsSlotValid", "id": @{SmartObjectSystem:IsSlotValid}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" } ], "returns": "bool", "pure": true },
  { "name": "Slots", "id": @{SmartObjectSystem:Slots}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" } ], "returns": "Array<SmartObjectSlotHandle>", "pure": true },
  { "name": "CanClaim", "id": @{SmartObjectSystem:CanClaim}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "priority", "type": "SmartObjectClaimPriority" } ], "returns": "bool", "pure": true },
  { "name": "Claim", "id": @{SmartObjectSystem:Claim}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "user", "type": "Actor?" }, { "name": "priority", "type": "SmartObjectClaimPriority" } ], "returns": "SmartObjectClaimHandle?" },
  { "name": "ClaimNearest", "id": @{SmartObjectSystem:ClaimNearest}, "parameters": [ { "name": "search", "type": "SmartObjectSearch" }, { "name": "center", "type": "vec3" }, { "name": "extent", "type": "vec3" }, { "name": "user", "type": "Actor?" } ], "returns": "SmartObjectClaimHandle?" },
  { "name": "IsClaimValid", "id": @{SmartObjectSystem:IsClaimValid}, "parameters": [ { "name": "claim", "type": "SmartObjectClaimHandle" } ], "returns": "bool", "pure": true },
  { "name": "Occupy", "id": @{SmartObjectSystem:Occupy}, "parameters": [ { "name": "claim", "type": "SmartObjectClaimHandle" }, { "name": "behavior", "type": "Class<SmartObjectBehaviorDefinition>?" } ], "returns": "bool" },
  { "name": "Release", "id": @{SmartObjectSystem:Release}, "parameters": [ { "name": "claim", "type": "SmartObjectClaimHandle" } ], "returns": "bool" },
  { "name": "SlotState", "id": @{SmartObjectSystem:SlotState}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" } ], "returns": "SmartObjectSlotState?", "pure": true },
  { "name": "SlotTransform", "id": @{SmartObjectSystem:SlotTransform}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" } ], "returns": "Transform?", "pure": true },
  { "name": "OwnerActor", "id": @{SmartObjectSystem:OwnerActor}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" } ], "returns": "Actor?", "pure": true },
  { "name": "SetObjectEnabled", "id": @{SmartObjectSystem:SetObjectEnabled}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" }, { "name": "enabled", "type": "bool" } ], "returns": "bool" },
  { "name": "SetObjectEnabledForReason", "id": @{SmartObjectSystem:SetObjectEnabledForReason}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" }, { "name": "reason", "type": "Tag?" }, { "name": "enabled", "type": "bool" } ], "returns": "bool" },
  { "name": "IsObjectEnabled", "id": @{SmartObjectSystem:IsObjectEnabled}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" } ], "returns": "bool", "pure": true },
  { "name": "SetSlotEnabled", "id": @{SmartObjectSystem:SetSlotEnabled}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "enabled", "type": "bool" } ], "returns": "bool" },
  { "name": "IsSlotEnabled", "id": @{SmartObjectSystem:IsSlotEnabled}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" } ], "returns": "bool", "pure": true },
  { "name": "SetActorEnabled", "id": @{SmartObjectSystem:SetActorEnabled}, "parameters": [ { "name": "actor", "type": "Actor?" }, { "name": "enabled", "type": "bool" } ], "returns": "int32" },
  { "name": "HasTag", "id": @{SmartObjectSystem:HasTag}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool", "pure": true },
  { "name": "AddTag", "id": @{SmartObjectSystem:AddTag}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "RemoveTag", "id": @{SmartObjectSystem:RemoveTag}, "parameters": [ { "name": "object", "type": "SmartObjectHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "HasSlotTag", "id": @{SmartObjectSystem:HasSlotTag}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool", "pure": true },
  { "name": "AddSlotTag", "id": @{SmartObjectSystem:AddSlotTag}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "RemoveSlotTag", "id": @{SmartObjectSystem:RemoveSlotTag}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "SendSlotEvent", "id": @{SmartObjectSystem:SendSlotEvent}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "FindEntrance", "id": @{SmartObjectSystem:FindEntrance}, "parameters": [ { "name": "slot", "type": "SmartObjectSlotHandle" }, { "name": "user", "type": "Actor?" }, { "name": "locationType", "type": "SmartObjectLocationType" }, { "name": "selection", "type": "SmartObjectEntranceSelection" }, { "name": "from", "type": "vec3" } ], "returns": "SmartObjectEntrance?" },
  { "name": "SetBlackboardClaim", "id": @{SmartObjectSystem:SetBlackboardClaim}, "parameters": [ { "name": "blackboard", "type": "BlackboardComponent?" }, { "name": "key", "type": "string" }, { "name": "claim", "type": "SmartObjectClaimHandle" } ], "returns": "bool" },
  { "name": "BlackboardClaim", "id": @{SmartObjectSystem:BlackboardClaim}, "parameters": [ { "name": "blackboard", "type": "BlackboardComponent?" }, { "name": "key", "type": "string" } ], "returns": "SmartObjectClaimHandle?" },
  { "name": "Use", "id": @{SmartObjectSystem:Use}, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "claim", "type": "SmartObjectClaimHandle" } ], "returns": "SmartObjectUse?" },
  { "name": "UseAt", "id": @{SmartObjectSystem:UseAt}, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "claim", "type": "SmartObjectClaimHandle" } ], "returns": "SmartObjectUse?" } ] },
{ "name": "SmartObjectUse", "id": @{SmartObjectUse}, "kind": "object", "functions": [
  { "name": "IsFinished", "id": @{SmartObjectUse:IsFinished}, "returns": "bool", "pure": true },
  { "name": "Succeeded", "id": @{SmartObjectUse:Succeeded}, "returns": "bool", "pure": true },
  { "name": "AbortReason", "id": @{SmartObjectUse:AbortReason}, "returns": "InteractionAbortReason", "pure": true },
  { "name": "Abort", "id": @{SmartObjectUse:Abort} } ], "events": [
  { "name": "Finished", "id": @{SmartObjectUse.finished} } ] }
] })";

} // namespace

Result<void> InteractionScriptSession::Initialize(Engine& engine) noexcept {
    static_cast<void>(engine);
    return Result<void>::Success();
}

Span<const SubsystemKey> InteractionScriptSession::OuterObjectKeys() const noexcept {
    static const SubsystemKey keys[] = {SubsystemKeyOf<ScriptSession>()};
    return keys;
}

void* InteractionScriptSession::FindOuterObject(SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? &session_ : nullptr;
}

void InteractionScriptSession::OnWorldDestroyed(Engine& engine, World& world) noexcept {
    static_cast<void>(engine);
    if (session_.BoundWorld() == &world) {
        CHECK(session_.EndWorld(world));
    }
}

void InteractionScripts::UseSession(InteractionWorld& world) noexcept {
    static const EngineSubsystemType types[] = {
        MakeSubsystemType<EngineSubsystem, InteractionScriptSession>("InteractionScripts")};
    world.config.subsystems = types;
}

bool InteractionScripts::AttachTo(InteractionWorld& world) noexcept {
    using test::script_runtime::FailWith;
    using test::script_runtime::NamedTypeId;
    const NamedTypeId named[] = {
        {"InteractionAbortReason", TypeIdOf<InteractionAbortReason>()},
        {"SmartObjectChangeReason", TypeIdOf<SmartObjectChangeReason>()},
        {"SmartObjectClaimPriority", TypeIdOf<SmartObjectClaimPriority>()},
        {"SmartObjectEntranceSelection", TypeIdOf<SmartObjectEntranceSelection>()},
        {"SmartObjectLocationType", TypeIdOf<SmartObjectLocationType>()},
        {"SmartObjectSlotState", TypeIdOf<SmartObjectSlotState>()}};
    const sparks::BytecodeModule* const module =
        test::script_runtime::CompileProgram(world.Current().Objects().Types(), scriptAllocator,
                                             compiled, program, InteractionScriptSchema, named);
    auto* const scripts = world.engine->GetSubsystem<InteractionScriptSession>();
    if (module == nullptr || scripts == nullptr) {
        return false;
    }

    StringBuilder<256> reason(scriptAllocator);
    return scripts->Session().AddModule(*module, reason) || FailWith("module", reason.View());
}

} // namespace rocks::interaction_test
