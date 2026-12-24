#include "AbilityScriptTestSupport.h"

#include <Abilities/AbilityEffectOutcome.generated.h>
#include <Abilities/AbilityEffectRefusal.generated.h>
#include <Abilities/AbilityTargetSelf.generated.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>

// ScriptAbilityScene의 정의다.
namespace rocks::ability_test {

namespace {

using test::script_runtime::FailWith;
using test::script_runtime::NamedTypeId;

constexpr usize ReasonBytes = 256;

// 능력을 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView AbilityScriptSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "PrimitiveComponent", "id": @{PrimitiveComponent}, "kind": "object", "base": "Component" },
{ "name": "AbilitySystemComponent", "id": @{AbilitySystemComponent}, "kind": "object", "base": "Component" },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{ScriptWorldContext}, "kind": "object", "functions": [
  { "name": "System", "id": @{ScriptWorldContext:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "HitResult", "id": @{HitResult}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Distance", "id": @{HitResult.distance}, "type": "float64", "access": "read" },
  { "name": "ImpactPoint", "id": @{HitResult.impactPoint}, "type": "vec3", "access": "read" } ] },
{ "name": "TraceHit", "id": @{TraceHit}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Hit", "id": @{TraceHit.hit}, "type": "HitResult", "access": "read" },
  { "name": "HitActor", "id": @{TraceHit.actor}, "type": "Actor?", "access": "read" },
  { "name": "HitComponent", "id": @{TraceHit.component}, "type": "PrimitiveComponent?", "access": "read" } ] },
{ "name": "AbilityEffectOutcome", "id": @{AbilityEffectOutcome}, "kind": "enum", "cases": [ "Refused", "Executed", "Attached" ] },
{ "name": "AbilityEffectRefusal", "id": @{AbilityEffectRefusal}, "kind": "enum", "cases": [ "None", "StackOverflow", "InvalidMagnitude", "InvalidDuration", "TooDeep", "Rule", "Immune" ] },
{ "name": "AbilityTargetSelf", "id": @{AbilityTargetSelf}, "kind": "enum", "cases": [ "Any", "OnlySelf", "ExceptSelf" ] },
{ "name": "AbilityHandle", "id": @{AbilityHandle}, "kind": "struct", "constructible": false },
{ "name": "AbilityEffectHandle", "id": @{AbilityEffectHandle}, "kind": "struct", "constructible": false },
{ "name": "AbilityEffectApplied", "id": @{AbilityEffectApplied}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Outcome", "id": @{AbilityEffectApplied.outcome}, "type": "AbilityEffectOutcome", "access": "read" },
  { "name": "Refusal", "id": @{AbilityEffectApplied.refusal}, "type": "AbilityEffectRefusal", "access": "read" },
  { "name": "SkippedModifiers", "id": @{AbilityEffectApplied.skippedModifiers}, "type": "uint32", "access": "read" },
  { "name": "FailedModifiers", "id": @{AbilityEffectApplied.failedModifiers}, "type": "uint32", "access": "read" },
  { "name": "AddedStacks", "id": @{AbilityEffectApplied.addedStacks}, "type": "uint32", "access": "read" },
  { "name": "Effect", "id": @{AbilityEffectApplied.effect}, "type": "AbilityEffectHandle", "access": "read" } ] },
{ "name": "AbilityCooldownTime", "id": @{AbilityCooldownTime}, "kind": "struct", "constructible": false, "fields": [
  { "name": "Remaining", "id": @{AbilityCooldownTime.remaining}, "type": "float32", "access": "read" },
  { "name": "Duration", "id": @{AbilityCooldownTime.duration}, "type": "float32", "access": "read" },
  { "name": "Endless", "id": @{AbilityCooldownTime.endless}, "type": "bool", "access": "read" } ] },
{ "name": "AbilityTargetFilter", "id": @{AbilityTargetFilter}, "kind": "struct", "fields": [
  { "name": "Self", "id": @{AbilityTargetFilter.self}, "type": "AbilityTargetSelf", "access": "readWrite" },
  { "name": "RequiredClass", "id": @{AbilityTargetFilter.requiredClass}, "type": "Class<Actor>?", "access": "readWrite" },
  { "name": "Reversed", "id": @{AbilityTargetFilter.reversed}, "type": "bool", "access": "readWrite" },
  { "name": "Unique", "id": @{AbilityTargetFilter.unique}, "type": "bool", "access": "readWrite" } ] },
{ "name": "AbilityScriptEvent", "id": @{AbilityScriptEvent}, "kind": "struct", "fields": [
  { "name": "EventTag", "id": @{AbilityScriptEvent.tag}, "type": "Tag?", "access": "readWrite" },
  { "name": "Magnitude", "id": @{AbilityScriptEvent.magnitude}, "type": "float32", "access": "readWrite" },
  { "name": "Instigator", "id": @{AbilityScriptEvent.instigator}, "type": "Actor?", "access": "readWrite" },
  { "name": "Target", "id": @{AbilityScriptEvent.target}, "type": "Actor?", "access": "readWrite" },
  { "name": "OptionalObject", "id": @{AbilityScriptEvent.optionalObject}, "type": "Object?", "access": "readWrite" },
  { "name": "OptionalObject2", "id": @{AbilityScriptEvent.optionalObject2}, "type": "Object?", "access": "readWrite" },
  { "name": "InstigatorTags", "id": @{AbilityScriptEvent.instigatorTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "TargetTags", "id": @{AbilityScriptEvent.targetTags}, "type": "TagSet", "access": "readWrite" },
  { "name": "Targets", "id": @{AbilityScriptEvent.targets}, "type": "AbilityTargets?", "access": "readWrite" } ] },
{ "name": "AbilityScriptObject", "id": @{AbilityScriptObject}, "kind": "object", "functions": [
  { "name": "KeepWith", "id": @{AbilityScriptObject:KeepWith}, "parameters": [ { "name": "owner", "type": "Object?" } ] },
  { "name": "IsUsable", "id": @{AbilityScriptObject:IsUsable}, "returns": "bool", "pure": true } ] },
{ "name": "AbilityEffectSpecObject", "id": @{AbilityEffectSpecObject}, "kind": "object", "base": "AbilityScriptObject", "functions": [
  { "name": "Level", "id": @{AbilityEffectSpecObject:EffectLevel}, "returns": "float32", "pure": true },
  { "name": "SetLevel", "id": @{AbilityEffectSpecObject:SetLevel}, "parameters": [ { "name": "level", "type": "float32" } ], "returns": "bool" },
  { "name": "SetCallerValue", "id": @{AbilityEffectSpecObject:SetCallerValue}, "parameters": [ { "name": "tag", "type": "Tag?" }, { "name": "value", "type": "float32" } ], "returns": "bool" },
  { "name": "SetCallerValueByName", "id": @{AbilityEffectSpecObject:SetCallerValueByName}, "parameters": [ { "name": "name", "type": "string" }, { "name": "value", "type": "float32" } ], "returns": "bool" },
  { "name": "CallerValue", "id": @{AbilityEffectSpecObject:CallerValue}, "parameters": [ { "name": "tag", "type": "Tag?" } ], "returns": "float32?", "pure": true },
  { "name": "CallerValueByName", "id": @{AbilityEffectSpecObject:CallerValueByName}, "parameters": [ { "name": "name", "type": "string" } ], "returns": "float32?", "pure": true },
  { "name": "SetDuration", "id": @{AbilityEffectSpecObject:SetDuration}, "parameters": [ { "name": "seconds", "type": "float32" } ], "returns": "bool" },
  { "name": "StackCount", "id": @{AbilityEffectSpecObject:StackCount}, "returns": "int32", "pure": true },
  { "name": "SetStackCount", "id": @{AbilityEffectSpecObject:SetStackCount}, "parameters": [ { "name": "count", "type": "int32" } ], "returns": "bool" },
  { "name": "AddGrantedTag", "id": @{AbilityEffectSpecObject:AddGrantedTag}, "parameters": [ { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "AddAssetTag", "id": @{AbilityEffectSpecObject:AddAssetTag}, "parameters": [ { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "Instigator", "id": @{AbilityEffectSpecObject:Instigator}, "returns": "Actor?", "pure": true },
  { "name": "Causer", "id": @{AbilityEffectSpecObject:Causer}, "returns": "Actor?", "pure": true },
  { "name": "SetCauser", "id": @{AbilityEffectSpecObject:SetCauser}, "parameters": [ { "name": "causer", "type": "Actor?" } ], "returns": "bool" },
  { "name": "SourceObject", "id": @{AbilityEffectSpecObject:SourceObject}, "returns": "Object?", "pure": true },
  { "name": "SetSourceObject", "id": @{AbilityEffectSpecObject:SetSourceObject}, "parameters": [ { "name": "source", "type": "Object?" } ], "returns": "bool" },
  { "name": "Hit", "id": @{AbilityEffectSpecObject:Hit}, "returns": "TraceHit?", "pure": true },
  { "name": "SetHit", "id": @{AbilityEffectSpecObject:SetHit}, "parameters": [ { "name": "hit", "type": "TraceHit" } ], "returns": "bool" },
  { "name": "Origin", "id": @{AbilityEffectSpecObject:Origin}, "returns": "vec3?", "pure": true },
  { "name": "SetOrigin", "id": @{AbilityEffectSpecObject:SetOrigin}, "parameters": [ { "name": "location", "type": "vec3" } ], "returns": "bool" },
  { "name": "ApplyTo", "id": @{AbilityEffectSpecObject:ApplyTo}, "parameters": [ { "name": "target", "type": "Object?" } ], "returns": "AbilityEffectApplied?" },
  { "name": "ApplyToTargets", "id": @{AbilityEffectSpecObject:ApplyToTargets}, "parameters": [ { "name": "targets", "type": "AbilityTargets?" } ], "returns": "int32" },
  { "name": "Copy", "id": @{AbilityEffectSpecObject:Copy}, "returns": "AbilityEffectSpecObject?" } ] },
{ "name": "AbilityTargets", "id": @{AbilityTargets}, "kind": "object", "base": "AbilityScriptObject", "functions": [
  { "name": "Count", "id": @{AbilityTargets:Count}, "returns": "int32", "pure": true },
  { "name": "ActorsAt", "id": @{AbilityTargets:ActorsAt}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<Actor>", "pure": true },
  { "name": "AllActors", "id": @{AbilityTargets:AllActors}, "returns": "Array<Actor>", "pure": true },
  { "name": "HasActor", "id": @{AbilityTargets:HasActor}, "parameters": [ { "name": "actor", "type": "Actor?" } ], "returns": "bool", "pure": true },
  { "name": "LocationAt", "id": @{AbilityTargets:LocationAt}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "vec3?", "pure": true },
  { "name": "OriginAt", "id": @{AbilityTargets:OriginAt}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "vec3?", "pure": true },
  { "name": "HitAt", "id": @{AbilityTargets:HitAt}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "TraceHit?", "pure": true },
  { "name": "AddActor", "id": @{AbilityTargets:AddActor}, "parameters": [ { "name": "actor", "type": "Actor?" } ], "returns": "bool" },
  { "name": "AddHit", "id": @{AbilityTargets:AddHit}, "parameters": [ { "name": "hit", "type": "TraceHit" } ], "returns": "bool" },
  { "name": "AddLocation", "id": @{AbilityTargets:AddLocation}, "parameters": [ { "name": "origin", "type": "vec3" }, { "name": "location", "type": "vec3" } ], "returns": "bool" },
  { "name": "Append", "id": @{AbilityTargets:Append}, "parameters": [ { "name": "targets", "type": "AbilityTargets?" } ], "returns": "bool" } ] },
{ "name": "AbilityWorldSystem", "id": @{AbilityWorldSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "Find", "id": @{AbilityWorldSystem:Find}, "parameters": [ { "name": "target", "type": "Object?" } ], "returns": "AbilitySystemComponent?", "pure": true },
  { "name": "SendEvent", "id": @{AbilityWorldSystem:SendEvent}, "parameters": [ { "name": "target", "type": "Object?" }, { "name": "eventData", "type": "AbilityScriptEvent" } ], "returns": "int32" },
  { "name": "MakeTargets", "id": @{AbilityWorldSystem:MakeTargets}, "returns": "AbilityTargets?" },
  { "name": "IsSameAbility", "id": @{AbilityWorldSystem:IsSameAbility}, "parameters": [ { "name": "left", "type": "AbilityHandle" }, { "name": "right", "type": "AbilityHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsSameEffect", "id": @{AbilityWorldSystem:IsSameEffect}, "parameters": [ { "name": "left", "type": "AbilityEffectHandle" }, { "name": "right", "type": "AbilityEffectHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsAbilitySet", "id": @{AbilityWorldSystem:IsAbilitySet}, "parameters": [ { "name": "ability", "type": "AbilityHandle" } ], "returns": "bool", "pure": true },
  { "name": "IsEffectSet", "id": @{AbilityWorldSystem:IsEffectSet}, "parameters": [ { "name": "effect", "type": "AbilityEffectHandle" } ], "returns": "bool", "pure": true } ] },
{ "name": "Ability", "id": @{Ability}, "kind": "object", "scriptExtensible": true, "worldAccess": true, "functions": [
  { "name": "IsActive", "id": @{Ability:IsActive}, "returns": "bool", "pure": true },
  { "name": "IsInputHeld", "id": @{Ability:IsInputHeld}, "returns": "bool", "pure": true },
  { "name": "GrantHandle", "id": @{Ability:GrantHandle}, "returns": "AbilityHandle", "pure": true },
  { "name": "Level", "id": @{Ability:Level}, "returns": "float32", "pure": true },
  { "name": "CooldownRemaining", "id": @{Ability:CooldownRemaining}, "returns": "AbilityCooldownTime?", "pure": true },
  { "name": "ReceiveCanActivate", "id": @{Ability:ReceiveCanActivate}, "overridable": true, "returns": "Result<bool>" },
  { "name": "ReceiveCanActivateFromEvent", "id": @{Ability:ReceiveCanActivateFromEvent}, "overridable": true, "parameters": [ { "name": "eventData", "type": "AbilityScriptEvent" } ], "returns": "Result<bool>" },
  { "name": "ReceiveActivate", "id": @{Ability:ReceiveActivate}, "overridable": true },
  { "name": "ReceiveActivateFromEvent", "id": @{Ability:ReceiveActivateFromEvent}, "overridable": true, "parameters": [ { "name": "eventData", "type": "AbilityScriptEvent" } ] },
  { "name": "ReceiveEnd", "id": @{Ability:ReceiveEnd}, "overridable": true, "parameters": [ { "name": "cancelled", "type": "bool" } ] },
  { "name": "ReceiveGranted", "id": @{Ability:ReceiveGranted}, "overridable": true },
  { "name": "ReceiveRemoved", "id": @{Ability:ReceiveRemoved}, "overridable": true },
  { "name": "ReceiveAvatarSet", "id": @{Ability:ReceiveAvatarSet}, "overridable": true },
  { "name": "ReceiveInputPressed", "id": @{Ability:ReceiveInputPressed}, "overridable": true },
  { "name": "ReceiveInputReleased", "id": @{Ability:ReceiveInputReleased}, "overridable": true },
  { "name": "ReceivePrepareCost", "id": @{Ability:ReceivePrepareCost}, "overridable": true, "parameters": [ { "name": "spec", "type": "AbilityEffectSpecObject?" } ], "returns": "Result<void>" },
  { "name": "ReceivePrepareCooldown", "id": @{Ability:ReceivePrepareCooldown}, "overridable": true, "parameters": [ { "name": "spec", "type": "AbilityEffectSpecObject?" } ], "returns": "Result<void>" },
  { "name": "ReceiveCanPayExtraCost", "id": @{Ability:ReceiveCanPayExtraCost}, "overridable": true, "returns": "Result<bool>" },
  { "name": "ReceivePayExtraCost", "id": @{Ability:ReceivePayExtraCost}, "overridable": true },
  { "name": "AddFailureReason", "id": @{Ability:ScriptAddFailureReason}, "parameters": [ { "name": "tag", "type": "Tag?" } ], "returns": "bool" },
  { "name": "Commit", "id": @{Ability:ScriptCommit}, "returns": "bool" },
  { "name": "CommitCost", "id": @{Ability:ScriptCommitCost}, "returns": "bool" },
  { "name": "CommitCooldown", "id": @{Ability:ScriptCommitCooldown}, "returns": "bool" },
  { "name": "End", "id": @{Ability:ScriptEnd} },
  { "name": "Cancel", "id": @{Ability:ScriptCancel} },
  { "name": "SetCancelable", "id": @{Ability:ScriptSetCancelable}, "parameters": [ { "name": "cancelable", "type": "bool" } ] },
  { "name": "SetBlocking", "id": @{Ability:ScriptSetBlocking}, "parameters": [ { "name": "blocking", "type": "bool" } ] },
  { "name": "MakeEffectSpec", "id": @{Ability:ScriptMakeEffectSpec}, "parameters": [ { "name": "effect", "type": "string" } ], "returns": "AbilityEffectSpecObject?" },
  { "name": "ApplyEffect", "id": @{Ability:ScriptApplyEffect}, "parameters": [ { "name": "effect", "type": "string" } ], "returns": "AbilityEffectApplied?" },
  { "name": "ApplyEffectTo", "id": @{Ability:ScriptApplyEffectTo}, "parameters": [ { "name": "target", "type": "Object?" }, { "name": "effect", "type": "string" } ], "returns": "AbilityEffectApplied?" },
  { "name": "ApplyEffectToTargets", "id": @{Ability:ScriptApplyEffectToTargets}, "parameters": [ { "name": "targets", "type": "AbilityTargets?" }, { "name": "effect", "type": "string" } ], "returns": "int32" },
  { "name": "MakeTargets", "id": @{Ability:ScriptMakeTargets}, "returns": "AbilityTargets?" },
  { "name": "FilterTargets", "id": @{Ability:ScriptFilterTargets}, "parameters": [ { "name": "targets", "type": "AbilityTargets?" }, { "name": "filter", "type": "AbilityTargetFilter" } ], "returns": "AbilityTargets?" },
  { "name": "SpawnActor", "id": @{Ability:ScriptSpawnActor}, "parameters": [ { "name": "at", "type": "Transform" }, { "name": "type", "type": "Class<Actor>?" } ], "returns": "Actor?" },
  { "name": "EndState", "id": @{Ability:ScriptEndState}, "parameters": [ { "name": "state", "type": "string" } ], "returns": "int32" },
  { "name": "EndAllStates", "id": @{Ability:ScriptEndAllStates}, "returns": "int32" },
  { "name": "AbilitySystem", "id": @{Ability:ScriptAbilitySystem}, "returns": "AbilitySystemComponent?", "pure": true },
  { "name": "OwnerActor", "id": @{Ability:ScriptOwnerActor}, "returns": "Actor?", "pure": true },
  { "name": "AvatarActor", "id": @{Ability:ScriptAvatarActor}, "returns": "Actor?", "pure": true },
  { "name": "SourceObject", "id": @{Ability:ScriptSourceObject}, "returns": "Object?", "pure": true } ] }
] })";

// World가 바깥 계층에서 찾는 session이다.
void* FindAbilitySession(const void* context, SubsystemKey key) noexcept {
    return key == SubsystemKeyOf<ScriptSession>() ? const_cast<void*>(context) : nullptr;
}

const WorldSubsystemType AbilityScriptSubsystems[] = {ScriptWorldSubsystem::Type()};

void EndScripts(void* context, World& world) noexcept {
    CHECK(static_cast<ScriptSession*>(context)->EndWorld(world));
}

// program을 컴파일한 모듈이다. 실패하면 까닭을 출력하고 null이다.
const sparks::BytecodeModule* CompileAbilities(TypeRegistry& types, Allocator& allocator,
                                               test::script_runtime::Compiled& compiled,
                                               const NamedProgram& program) noexcept {
    const NamedTypeId named[] = {{"AbilityEffectOutcome", TypeIdOf<AbilityEffectOutcome>()},
                                 {"AbilityEffectRefusal", TypeIdOf<AbilityEffectRefusal>()},
                                 {"AbilityTargetSelf", TypeIdOf<AbilityTargetSelf>()}};
    return test::script_runtime::CompileProgram(types, allocator, compiled, program,
                                                AbilityScriptSchema, named);
}

} // namespace

ScriptAbilityScene::ScriptAbilityScene(const NamedProgram& used, bool withPhysics) noexcept
    : AbilityScripts(used),
      AbilityListScene(WorldKind::Game, withPhysics, {&FindAbilitySession, &session},
                       AbilityScriptSubsystems) {
    world.onEnded = &EndScripts;
    world.endedContext = &session;
    ready = Attach();
}

ScriptAbilityScene::~ScriptAbilityScene() {
    recording.Reset();
    world.End();
    if (assetSession.BoundRegistry() == nullptr) {
        return;
    }

    // Registry가 비어야 스크립트 클래스를 등록에서 뺄 수 있다.
    assets.packages.Clear();
    CHECK(assets.assets.Shutdown(assets.access));
    CHECK(assetSession.ReleaseRegistry(assets.assets));
}

bool ScriptAbilityScene::Attach() noexcept {
    const sparks::BytecodeModule* const module =
        CompileAbilities(world.types, allocator, compiled, program);
    if (module == nullptr) {
        return false;
    }

    StringBuilder<ReasonBytes> reason(allocator);
    if (!session.AddModule(*module, reason)) {
        return FailWith("module", reason.View());
    }

    if (!assetSession.AddModule(*module, reason) ||
        !assetSession.BindRegistry(assets.assets, assets.access,
                                   ScriptRegistryContext{nullptr, &world.dictionary}, reason)) {
        return FailWith("asset module", reason.View());
    }

    return true;
}

bool ScriptAbilityScene::Reload(const NamedProgram& next) noexcept {
    const sparks::BytecodeModule* const module =
        CompileAbilities(world.types, allocator, reloaded, next);
    if (module == nullptr) {
        return false;
    }

    const sparks::BytecodeModule* const modules[] = {module};
    return session.RequestReload(modules, sparks::VmReloadExecutions::Cancel).IsOk();
}

ObjectHandle ScriptAbilityScene::SpawnScript(StringView className) noexcept {
    const auto made = world.world->SpawnActor(program.ClassId(className));
    if (!made) {
        platform::Fatal("Test script actor could not be spawned");
    }

    return made.Value();
}

void ScriptAbilityScene::SetInt(ObjectHandle object, StringView name, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    Set(object, name, value);
}

void ScriptAbilityScene::SetBool(ObjectHandle object, StringView name, bool state) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = state;
    Set(object, name, value);
}

void ScriptAbilityScene::SetObject(ObjectHandle object, StringView name,
                                   ObjectHandle target) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    Set(object, name, value);
}

void ScriptAbilityScene::SetClass(ObjectHandle object, StringView name, TypeId type) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = Guid{type.high, type.low};
    Set(object, name, value);
}

void ScriptAbilityScene::Set(ObjectHandle object, StringView name,
                             const FieldValue& value) noexcept {
    if (!test::script_runtime::SetFieldValue(world.world->Objects(), world.world->Access(), object,
                                             program.IdOf(name), value)) {
        platform::Fatal("Test script field could not be set");
    }
}

} // namespace rocks::ability_test
