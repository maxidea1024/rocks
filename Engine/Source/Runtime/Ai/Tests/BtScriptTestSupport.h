#pragma once

#include <Ai/Tests/BehaviorTreeRunSupport.h>

#include <Ai/AiModule.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Navigation/NavigationModule.h>
#include <Object/PropertyBag.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <World/World.h>
#include <stdio.h>

// Sparks 스크립트 노드 시험의 공용 도움이다(Docs/Design/AiRuntime 14.11절·14.12절): 스크립트 기반
// 셋의 schema, 클래스·필드 이름표로 만드는 manifest, Sparks 프로그램을 붙인 World(ScriptBtWorld).
namespace rocks::test::ai_bt_script {

using ai_bt_run::FindRuntimeNode;
using test::script_runtime::Compiled;
using test::script_runtime::FailWith;
using test::script_world::FindSession;
using test::script_world::Logs;

inline constexpr double Frame = 1.0 / 60.0;
// 조건을 기다리는 frame 상한이다.
inline constexpr int MaxFrames = 120;
// float 지난 시간 비교 허용치다.
inline constexpr float DeltaTolerance = 1.0e-4f;
// WorldDesc::context 앞 칸이다(뒤 칸은 World마다 늘린다 — 살아 있는 World끼리 겹치지 않는다).
inline constexpr uint64 ScriptBtContext = 0x42545343ull;
inline uint32 scriptBtWorldsMade = 0;

inline constexpr usize ScriptSchemaBytes = 32768;
inline constexpr usize ScriptManifestBytes = 12288;
// 클래스와 필드의 안정 ID는 이름표의 순서로 준다.
inline constexpr uint64 FirstScriptId = 0xb01;
// 어느 Registry에도 없는 클래스다(만들기 실패).
inline constexpr TypeId MissingScriptClass{0, 0xaff};

// 닫힌 타입들이다. 문서는 ScriptTypeSchema, ScriptBoardSchema, ScriptNodeSchema를 이은 것이다.
inline constexpr StringView ScriptTypeSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "BtNodeResult", "id": @{BtNodeResult}, "kind": "enum", "cases": [ "Succeeded", "Failed", "Aborted", "InProgress" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object" },
{ "name": "Pawn", "id": @{Pawn}, "kind": "object" },
{ "name": "AiController", "id": @{AiController}, "kind": "object" },
)";

// blackboard key 타입, 두 컴포넌트, 노드 공통 기반이다(14.9절).
inline constexpr StringView ScriptBoardSchema =
    R"({ "name": "BlackboardScriptKey", "id": @{BlackboardScriptKey}, "kind": "struct", "fields": [
  { "name": "KeyName", "id": @{BlackboardScriptKey.keyName}, "type": "string", "access": "readWrite" },
  { "name": "NoneIsAllowed", "id": @{BlackboardScriptKey.noneIsAllowed}, "type": "bool", "access": "readWrite" } ] },
{ "name": "BehaviorTreeComponent", "id": @{BehaviorTreeComponent}, "kind": "object" },
{ "name": "BlackboardComponent", "id": @{BlackboardComponent}, "kind": "object", "functions": [
  { "name": "ValueAsObject", "id": @{BlackboardComponent:ScriptValueAsObject}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Object?" },
  { "name": "ValueAsActor", "id": @{BlackboardComponent:ScriptValueAsActor}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Actor?" },
  { "name": "ValueAsClass", "id": @{BlackboardComponent:ScriptValueAsClass}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Class<Actor>?" },
  { "name": "ValueAsEnum", "id": @{BlackboardComponent:ScriptValueAsEnum}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "uint8" },
  { "name": "ValueAsInt", "id": @{BlackboardComponent:ScriptValueAsInt}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "int32" },
  { "name": "ValueAsFloat", "id": @{BlackboardComponent:ScriptValueAsFloat}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "float32" },
  { "name": "ValueAsBool", "id": @{BlackboardComponent:ScriptValueAsBool}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "bool" },
  { "name": "ValueAsVector", "id": @{BlackboardComponent:ScriptValueAsVector}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "vec3" },
  { "name": "ValueAsRotator", "id": @{BlackboardComponent:ScriptValueAsRotator}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Rotator" },
  { "name": "ValueAsString", "id": @{BlackboardComponent:ScriptValueAsString}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Result<string>" },
  { "name": "ValueAsName", "id": @{BlackboardComponent:ScriptValueAsName}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Result<string>" },
  { "name": "SetValueAsObject", "id": @{BlackboardComponent:ScriptSetValueAsObject}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "Object?" } ], "returns": "Result<void>" },
  { "name": "SetValueAsClass", "id": @{BlackboardComponent:ScriptSetValueAsClass}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "Class<Actor>?" } ], "returns": "Result<void>" },
  { "name": "SetValueAsEnum", "id": @{BlackboardComponent:ScriptSetValueAsEnum}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "uint8" } ], "returns": "Result<void>" },
  { "name": "SetValueAsInt", "id": @{BlackboardComponent:ScriptSetValueAsInt}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "int32" } ], "returns": "Result<void>" },
  { "name": "SetValueAsFloat", "id": @{BlackboardComponent:ScriptSetValueAsFloat}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "float32" } ], "returns": "Result<void>" },
  { "name": "SetValueAsBool", "id": @{BlackboardComponent:ScriptSetValueAsBool}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "SetValueAsVector", "id": @{BlackboardComponent:ScriptSetValueAsVector}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "vec3" } ], "returns": "Result<void>" },
  { "name": "SetValueAsRotator", "id": @{BlackboardComponent:ScriptSetValueAsRotator}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "Rotator" } ], "returns": "Result<void>" },
  { "name": "SetValueAsString", "id": @{BlackboardComponent:ScriptSetValueAsString}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "string" } ], "returns": "Result<void>" },
  { "name": "SetValueAsName", "id": @{BlackboardComponent:ScriptSetValueAsName}, "parameters": [ { "name": "key", "type": "string" }, { "name": "value", "type": "string" } ], "returns": "Result<void>" },
  { "name": "IsVectorValueSet", "id": @{BlackboardComponent:ScriptIsVectorValueSet}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "bool" },
  { "name": "LocationFromEntry", "id": @{BlackboardComponent:ScriptLocationFromEntry}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Result<vec3>" },
  { "name": "RotationFromEntry", "id": @{BlackboardComponent:ScriptRotationFromEntry}, "parameters": [ { "name": "key", "type": "string" } ], "returns": "Result<Rotator>" },
  { "name": "ClearValue", "id": @{BlackboardComponent:ScriptClearValue}, "parameters": [ { "name": "key", "type": "string" } ] } ] },
{ "name": "BtScriptNode", "id": @{BtScriptNode}, "kind": "object", "functions": [
  { "name": "OwnerActor", "id": @{BtScriptNode:OwnerActor}, "returns": "Actor?" },
  { "name": "OwnerController", "id": @{BtScriptNode:OwnerController}, "returns": "AiController?" },
  { "name": "OwnerComponent", "id": @{BtScriptNode:OwnerComponent}, "returns": "BehaviorTreeComponent?" },
  { "name": "OwnerBlackboard", "id": @{BtScriptNode:OwnerBlackboard}, "returns": "BlackboardComponent?" },
  { "name": "BlackboardValueAsObject", "id": @{BtScriptNode:BlackboardValueAsObject}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Object?" },
  { "name": "BlackboardValueAsActor", "id": @{BtScriptNode:BlackboardValueAsActor}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Actor?" },
  { "name": "BlackboardValueAsClass", "id": @{BtScriptNode:BlackboardValueAsClass}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Class<Actor>?" },
  { "name": "BlackboardValueAsEnum", "id": @{BtScriptNode:BlackboardValueAsEnum}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "uint8" },
  { "name": "BlackboardValueAsInt", "id": @{BtScriptNode:BlackboardValueAsInt}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "int32" },
  { "name": "BlackboardValueAsFloat", "id": @{BtScriptNode:BlackboardValueAsFloat}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "float32" },
  { "name": "BlackboardValueAsBool", "id": @{BtScriptNode:BlackboardValueAsBool}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "bool" },
  { "name": "BlackboardValueAsVector", "id": @{BtScriptNode:BlackboardValueAsVector}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "vec3" },
  { "name": "BlackboardValueAsRotator", "id": @{BtScriptNode:BlackboardValueAsRotator}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Rotator" },
  { "name": "BlackboardValueAsString", "id": @{BtScriptNode:BlackboardValueAsString}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Result<string>" },
  { "name": "BlackboardValueAsName", "id": @{BtScriptNode:BlackboardValueAsName}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ], "returns": "Result<string>" },
  { "name": "SetBlackboardValueAsObject", "id": @{BtScriptNode:SetBlackboardValueAsObject}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "Object?" } ] },
  { "name": "SetBlackboardValueAsClass", "id": @{BtScriptNode:SetBlackboardValueAsClass}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "Class<Actor>?" } ] },
  { "name": "SetBlackboardValueAsEnum", "id": @{BtScriptNode:SetBlackboardValueAsEnum}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "uint8" } ] },
  { "name": "SetBlackboardValueAsInt", "id": @{BtScriptNode:SetBlackboardValueAsInt}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "int32" } ] },
  { "name": "SetBlackboardValueAsFloat", "id": @{BtScriptNode:SetBlackboardValueAsFloat}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "float32" } ] },
  { "name": "SetBlackboardValueAsBool", "id": @{BtScriptNode:SetBlackboardValueAsBool}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "bool" } ] },
  { "name": "SetBlackboardValueAsVector", "id": @{BtScriptNode:SetBlackboardValueAsVector}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "vec3" } ] },
  { "name": "SetBlackboardValueAsRotator", "id": @{BtScriptNode:SetBlackboardValueAsRotator}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "Rotator" } ] },
  { "name": "SetBlackboardValueAsString", "id": @{BtScriptNode:SetBlackboardValueAsString}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "string" } ] },
  { "name": "SetBlackboardValueAsName", "id": @{BtScriptNode:SetBlackboardValueAsName}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" }, { "name": "value", "type": "string" } ] },
  { "name": "ClearBlackboardValue", "id": @{BtScriptNode:ClearBlackboardValue}, "parameters": [ { "name": "key", "type": "BlackboardScriptKey" } ] } ] },
)";

inline constexpr StringView ScriptNodeSchema =
    R"({ "name": "BtScriptTask", "id": @{BtScriptTask}, "kind": "object", "base": "BtScriptNode", "scriptExtensible": true, "functions": [
  { "name": "ReceiveExecute", "id": @{BtScriptTask:ReceiveExecute}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveExecuteAi", "id": @{BtScriptTask:ReceiveExecuteAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveAbort", "id": @{BtScriptTask:ReceiveAbort}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveAbortAi", "id": @{BtScriptTask:ReceiveAbortAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveTick", "id": @{BtScriptTask:ReceiveTick}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "ReceiveTickAi", "id": @{BtScriptTask:ReceiveTickAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "FinishExecute", "id": @{BtScriptTask:FinishExecute}, "parameters": [ { "name": "success", "type": "bool" } ] },
  { "name": "FinishAbort", "id": @{BtScriptTask:FinishAbort} },
  { "name": "IsTaskExecuting", "id": @{BtScriptTask:IsTaskExecuting}, "returns": "bool" },
  { "name": "IsTaskAborting", "id": @{BtScriptTask:IsTaskAborting}, "returns": "bool" } ] },
{ "name": "BtScriptDecorator", "id": @{BtScriptDecorator}, "kind": "object", "base": "BtScriptNode", "scriptExtensible": true, "functions": [
  { "name": "PerformConditionCheck", "id": @{BtScriptDecorator:PerformConditionCheck}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ], "returns": "Result<bool>" },
  { "name": "PerformConditionCheckAi", "id": @{BtScriptDecorator:PerformConditionCheckAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ], "returns": "Result<bool>" },
  { "name": "ReceiveExecutionStart", "id": @{BtScriptDecorator:ReceiveExecutionStart}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveExecutionStartAi", "id": @{BtScriptDecorator:ReceiveExecutionStartAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveExecutionFinish", "id": @{BtScriptDecorator:ReceiveExecutionFinish}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" }, { "name": "result", "type": "BtNodeResult" } ] },
  { "name": "ReceiveExecutionFinishAi", "id": @{BtScriptDecorator:ReceiveExecutionFinishAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" }, { "name": "result", "type": "BtNodeResult" } ] },
  { "name": "ReceiveObserverActivated", "id": @{BtScriptDecorator:ReceiveObserverActivated}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveObserverActivatedAi", "id": @{BtScriptDecorator:ReceiveObserverActivatedAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveObserverDeactivated", "id": @{BtScriptDecorator:ReceiveObserverDeactivated}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveObserverDeactivatedAi", "id": @{BtScriptDecorator:ReceiveObserverDeactivatedAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveTick", "id": @{BtScriptDecorator:ReceiveTick}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "ReceiveTickAi", "id": @{BtScriptDecorator:ReceiveTickAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "IsDecoratorExecutionActive", "id": @{BtScriptDecorator:IsDecoratorExecutionActive}, "returns": "bool" },
  { "name": "IsDecoratorObserverActive", "id": @{BtScriptDecorator:IsDecoratorObserverActive}, "returns": "bool" } ] },
{ "name": "BtScriptService", "id": @{BtScriptService}, "kind": "object", "base": "BtScriptNode", "scriptExtensible": true, "functions": [
  { "name": "ReceiveTick", "id": @{BtScriptService:ReceiveTick}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "ReceiveTickAi", "id": @{BtScriptService:ReceiveTickAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" }, { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "ReceiveSearchStart", "id": @{BtScriptService:ReceiveSearchStart}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveSearchStartAi", "id": @{BtScriptService:ReceiveSearchStartAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveActivation", "id": @{BtScriptService:ReceiveActivation}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveActivationAi", "id": @{BtScriptService:ReceiveActivationAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "ReceiveDeactivation", "id": @{BtScriptService:ReceiveDeactivation}, "overridable": true, "parameters": [ { "name": "owner", "type": "Actor?" } ] },
  { "name": "ReceiveDeactivationAi", "id": @{BtScriptService:ReceiveDeactivationAi}, "overridable": true, "parameters": [ { "name": "controller", "type": "AiController?" }, { "name": "pawn", "type": "Pawn?" } ] },
  { "name": "IsServiceActive", "id": @{BtScriptService:IsServiceActive}, "returns": "bool" } ] }
] })";

inline constexpr StringView ScriptNodeSchemas[] = {ScriptTypeSchema, ScriptBoardSchema,
                                                   ScriptNodeSchema};

// values에 이름 name, 종류 type의 멤버를 더한다.
inline bool AddMember(ai_bt_test::TreeEnv& scene, PropertyBag& values, StringView name,
                      PropertyBagPropertyType type) noexcept {
    Allocator& allocator = scene.registry.ObjectAllocator();
    PropertyBagPropertyDesc desc(allocator);
    desc.valueType = type;
    if (!desc.name.TryAssign(name)) {
        return false;
    }

    return values
        .AddProperties(scene.registry.Types(), allocator,
                       Span<const PropertyBagPropertyDesc>(&desc, 1))
        .IsOk();
}

// Sparks 프로그램 하나다. names는 클래스와 "클래스.필드"의 이름 모두이고, schemas를 이으면 컴파일에
// 쓰는 schema 문서다.
struct ScriptProgram {
    StringView text;
    Span<const StringView> names;
    Span<const StringView> schemas = ScriptNodeSchemas;

    // name(클래스나 필드)의 안정 ID다. 없으면 시험 실패 뒤 빈 ID다.
    Guid IdOf(StringView name) const noexcept {
        for (usize index = 0; index < names.Size(); ++index) {
            if (names[index] == name) {
                return Guid{0, FirstScriptId + index};
            }
        }

        FailWith("unknown script name", name);
        return {};
    }

    TypeId ClassId(StringView name) const noexcept {
        const Guid id = IdOf(name);
        return TypeId{id.high, id.low};
    }
};

// program을 types의 형식으로 컴파일한다(실패면 null).
inline const sparks::BytecodeModule* CompileScript(TypeRegistry& types, Allocator& allocator,
                                                   Compiled& compiled,
                                                   const ScriptProgram& program) noexcept {
    StringBuilder<ScriptManifestBytes> manifest(allocator);
    manifest.Append("{ \"schema\": 1, \"entries\": [");
    for (usize index = 0; index < program.names.Size(); ++index) {
        const StringView name = program.names[index];
        const bool field = name.Find(".", StringComparison::CaseSensitive) != StringView::NotFound;
        manifest.Append(index == 0 ? "\n" : ",\n");
        manifest.Append("{ \"kind\": \"").Append(field ? "field" : "type");
        manifest.Append("\", \"name\": \"Game/Main.").Append(name).Append("\", \"id\": ");
        test::script_runtime::AppendStableId(manifest, program.IdOf(name));
        manifest.Append(", \"aliases\": [], \"retired\": false }");
    }

    manifest.Append("\n] }");
    const test::script_runtime::NamedTypeId named[] = {{"BtNodeResult", TypeIdOf<BtNodeResult>()}};
    StringBuilder<ScriptSchemaBytes> schema(allocator);
    bool expanded = !manifest.HasFailed();
    for (const StringView part : program.schemas) {
        expanded = expanded && test::script_runtime::ExpandSchema(types, named, part, schema);
    }

    if (!expanded) {
        FailWith("schema", schema.View());
        return nullptr;
    }

    const sparks::BytecodeModule* const module =
        compiled.Build(schema.View(), program.text, "Main.spark", manifest.View());
    if (module == nullptr) {
        FailWith("compile", compiled.FirstDiagnostic());
    }

    return module;
}

// 타입·컴파일·session과 World 한 벌이다(Engine 없이 — 14.12절 시험 장면). 소멸은 소유 순서를
// 따른다: Shutdown → EndWorld → World 소멸 → session → 타입. 시험의 TreeEnv는 이것보다 먼저
// 선언한다(World 정리가 template 묶음의 시험 노드를 지우며 TreeEnv 기록을 쓴다).
struct ScriptBtWorld {
    explicit ScriptBtWorld(const ScriptProgram& used) noexcept
        : program(used), types(allocator), modules(types, allocator), names(allocator),
          compiled(allocator), rebuilt(allocator), session(allocator), reason(allocator) {
        prepared = Prepare();
    }

    ~ScriptBtWorld() {
        if (world) {
            auto shut = world->Shutdown();
            CHECK(shut.IsOk() || FailWith("shutdown", ErrorCodeName(shut.Error())));
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
            }

            world.Reset();
        }

        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    bool Prepare() noexcept {
        if (!names.Initialize().IsOk()) {
            return FailWith("names", "initialize");
        }

        if (!RegisterScriptWorldTypes(modules) || !RegisterAiTypes(modules) ||
            !RegisterNavigationTypes(modules)) {
            return FailWith("register", "types");
        }

        const sparks::BytecodeModule* const module =
            CompileScript(types, allocator, compiled, program);
        if (module == nullptr) {
            return false;
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // text로 다시 컴파일한 프로그램을 적용한다(R2 — 이름표는 같아야 한다).
    bool Reapply(StringView text) noexcept {
        const ScriptProgram next{text, program.names, program.schemas};
        auto made = UniquePtr<Compiled>::TryMake(allocator, allocator);
        if (!made || !rebuilt.TryPushBack(Move(made.Value()))) {
            return FailWith("reload", "memory");
        }

        const sparks::BytecodeModule* const modulesNow[] = {
            CompileScript(types, allocator, *rebuilt[rebuilt.Size() - 1], next)};
        if (modulesNow[0] == nullptr ||
            !session.RequestReload(modulesNow, sparks::VmReloadExecutions::Cancel)) {
            return FailWith("reload", "request");
        }

        Frames(1);
        return session.LastReload().error == ErrorCode::None ||
               FailWith("reload", ErrorCodeName(session.LastReload().error));
    }

    // name 클래스의 노드 필드 정수가 expected 이상인지다(읽지 못하면 거짓).
    bool IntAtLeast(ObjectHandle object, StringView name, int64 expected) noexcept {
        auto read = ReadInt(object, name);
        return read && read.Value() >= expected;
    }

    // World를 만들고 BeginPlay까지 한다. scripts가 거짓이면 스크립트 session이 없는 World다.
    // extras는 더할 subsystem이다(MaxExtraSubsystems개까지).
    bool Start(bool scripts = true, Span<const WorldSubsystemType> extras = {}) noexcept {
        WorldDesc desc;
        desc.name = "BtScriptNodes";
        desc.context = {ScriptBtContext, ++scriptBtWorldsMade};
        desc.timeStep = {Frame, 0.25, 8};
        desc.objects.names = &names;
        if (extras.Size() > MaxExtraSubsystems) {
            return FailWith("world", "too many extra subsystems");
        }

        WorldSubsystemType subsystems[1 + MaxExtraSubsystems];
        usize count = 0;
        if (scripts) {
            subsystems[count++] = ScriptWorldSubsystem::Type();
            desc.outerSubsystems = {&FindSession, &session};
        }

        for (const WorldSubsystemType& extra : extras) {
            subsystems[count++] = extra;
        }

        desc.subsystems = Span<const WorldSubsystemType>(subsystems, count);

        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", ErrorCodeName(created.Error()));
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() && world->BeginPlay().IsOk();
    }

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(world->Tick(Frame).IsOk());
        }
    }

    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit = MaxFrames) noexcept {
        for (int frame = 0; frame < limit; ++frame) {
            if (done()) {
                return true;
            }

            Frames(1);
        }

        return done();
    }

    // actor에 BehaviorTreeComponent를 붙인다(실패면 null).
    ObjectHandle AddBrain(ObjectHandle actor) noexcept {
        auto added = world->AddComponent<BehaviorTreeComponent>(actor);
        return added ? added.Value() : ObjectHandle{};
    }

    // 일반 Actor에 붙인 brain이다.
    ObjectHandle ActorBrain() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? AddBrain(actor.Value()) : ObjectHandle{};
    }

    // Pawn을 가진 AiController에 붙인 brain이다.
    ObjectHandle ControllerBrain() noexcept {
        auto controller = world->SpawnActor<AiController>();
        auto pawn = world->SpawnActor<Pawn>();
        if (!controller || !pawn) {
            return {};
        }

        auto possessed =
            world->With<Controller>(controller.Value(), [&](Controller& value) noexcept {
                return value.Possess(pawn.Value());
            });
        return possessed ? AddBrain(controller.Value()) : ObjectHandle{};
    }

    // 일반 Actor에 BlackboardComponent와 brain을 붙이고 set의 뿌리 트리 blackboard로 값을 만든다.
    // Name 값은 set을 만든 Registry의 이름 pool을 쓴다.
    ObjectHandle BoardBrain(const SharedPtr<const BehaviorTreeTemplateSet>& set) noexcept {
        auto actor = world->SpawnActor<Actor>();
        if (!actor || !world->AddComponent<BlackboardComponent>(actor.Value())) {
            return {};
        }

        const ObjectHandle brain = AddBrain(actor.Value());
        const bool initialized =
            !brain.IsNull() && OnBoard(brain, [&](BlackboardComponent& board) noexcept {
                CHECK(board.InitializeBlackboard(set->Template(0)->Blackboard()));
            });
        return initialized ? brain : ObjectHandle{};
    }

    ObjectHandle OwnerOf(ObjectHandle brain) noexcept {
        auto actor = world->With<BehaviorTreeComponent>(
            brain, [](BehaviorTreeComponent& value) noexcept { return value.GetOwner(); });
        return actor ? actor.Value() : ObjectHandle{};
    }

    // brain과 한 Actor에 있는 blackboard를 빌려 function(board)을 부른다.
    template <class Function>
    bool OnBoard(ObjectHandle brain, Function&& function) noexcept {
        const ObjectHandle board = world->FindComponent<BlackboardComponent>(OwnerOf(brain));
        auto done = world->With<BlackboardComponent>(board, Forward<Function>(function));
        return done.IsOk() || FailWith("blackboard", ErrorCodeName(done.Error()));
    }

    Result<void> StartTree(ObjectHandle brain, const SharedPtr<const BehaviorTreeTemplateSet>& set,
                           BtExecutionMode mode = BtExecutionMode::SingleRun) noexcept {
        return world->With<BehaviorTreeComponent>(
            brain,
            [&](BehaviorTreeComponent& value) noexcept { return value.StartTree(set, mode); });
    }

    void StopTree(ObjectHandle brain, BtStopMode mode = BtStopMode::Safe) noexcept {
        CHECK(world->With<BehaviorTreeComponent>(
            brain, [mode](BehaviorTreeComponent& value) noexcept { value.StopTree(mode); }));
    }

    // brain이 쥔 첫 스크립트 노드 객체다(없으면 null).
    ObjectHandle NodeObject(ObjectHandle brain) noexcept {
        auto first =
            world->With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
                const Span<const ObjectHandle> held = value.ScriptNodeObjects();
                return held.Size() != 0 ? held[0] : ObjectHandle{};
            });
        return first ? first.Value() : ObjectHandle{};
    }

    usize NodeObjectCount(ObjectHandle brain) noexcept {
        auto count =
            world->With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
                return value.ScriptNodeObjects().Size();
            });
        return count ? count.Value() : 0;
    }

    usize StackSize(ObjectHandle brain) noexcept {
        auto size = world->With<BehaviorTreeComponent>(
            brain, [](BehaviorTreeComponent& value) noexcept { return value.InstanceStackSize(); });
        return size ? size.Value() : 0;
    }

    // 실행 중인 뿌리 트리 task name의 상태다(없으면 Inactive).
    BtTaskStatus Status(ObjectHandle brain, StringView name) noexcept {
        auto status =
            world->With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
                const BehaviorTreeTemplate* tree = value.RootTemplate();
                const BtRuntimeNode* node =
                    tree != nullptr ? FindRuntimeNode(*tree, name) : nullptr;
                return node != nullptr && node->Kind() == BtRuntimeNodeKind::Task
                           ? value.TaskStatus(*static_cast<const BtRuntimeTask*>(node))
                           : BtTaskStatus::Inactive;
            });
        return status ? status.Value() : BtTaskStatus::Inactive;
    }

    // 파괴 요청 전의 생존 객체인지다.
    bool Alive(ObjectHandle object) noexcept {
        return world->Objects().DescribeOuter(world->Access(), object).IsOk();
    }

    // 노드 객체를 빌려 function(script)을 부른다(Borrow 동안만 — 빌리지 못하면 실패).
    template <class Script, class Function>
    bool OnScript(ObjectHandle object, Function&& function) noexcept {
        auto done = world->With<Script>(object, Forward<Function>(function));
        return done.IsOk() || FailWith("script", ErrorCodeName(done.Error()));
    }

    // name은 "클래스.필드"다.
    Result<void> ReadField(ObjectHandle object, StringView name, FieldValue& value) noexcept {
        const PathStep step{program.IdOf(name)};
        return PathRead(world->Objects(), world->Access(), object,
                        PropertyPath{Span<const PathStep>(&step, 1)}, value);
    }

    Result<int64> ReadInt(ObjectHandle object, StringView name) noexcept {
        FieldValue value(allocator);
        auto read = ReadField(object, name, value);
        return read ? Result<int64>::Success(value.signedInteger)
                    : Result<int64>::Failure(read.Error());
    }

    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        auto read = ReadInt(object, name);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (read.Value() != expected) {
            char text[128];
            snprintf(text, sizeof(text), "%.*s: actual %lld", static_cast<int>(name.ByteCount()),
                     name.Data(), static_cast<long long>(read.Value()));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    bool FloatNear(ObjectHandle object, StringView name, float expected) noexcept {
        FieldValue value(allocator);
        auto read = ReadField(object, name, value);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        const float actual = value.float32;
        const float difference = actual > expected ? actual - expected : expected - actual;
        if (difference > DeltaTolerance) {
            char text[128];
            snprintf(text, sizeof(text), "%.*s: actual %f", static_cast<int>(name.ByteCount()),
                     name.Data(), static_cast<double>(actual));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    Name Intern(StringView text) noexcept {
        NamePool* names = world->Objects().Names();
        auto interned =
            names != nullptr ? names->TryIntern(text) : Result<Name>::Failure(ErrorCode::NotReady);
        return interned ? interned.Value() : Name{};
    }

    static constexpr usize MaxExtraSubsystems = 2;

    const ScriptProgram program;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    Compiled compiled;
    Array<UniquePtr<Compiled>> rebuilt;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

inline usize ExecuteRuns(const ai_bt_test::TreeEnv& scene, StringView name) noexcept {
    return scene.events.CountOf(name, ai_fixture::TestEventKind::Execute);
}

} // namespace rocks::test::ai_bt_script
