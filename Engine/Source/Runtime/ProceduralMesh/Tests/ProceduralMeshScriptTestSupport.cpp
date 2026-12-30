#include "ProceduralMeshScriptTestSupport.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ProceduralMesh/ProceduralMeshCapOption.generated.h>
#include <ProceduralMesh/ProceduralMeshCapOption.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace procedural_mesh_script_test_support {

namespace {

using rocks::test::script_runtime::FailWith;
using rocks::test::script_runtime::NamedTypeId;

constexpr double FrameSeconds = 1.0 / 60.0;
// 스크립트의 on Start가 돌고 끝나는 frame 수다.
constexpr int StartFrames = 2;

// 절차 메시를 쓰는 Sparks에 보이는 것이다. 생성한 schema와 같고 쓰지 않는 멤버만 뺐다.
constexpr StringView Schema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "MaterialBase", "id": @{MaterialBase}, "kind": "asset" },
{ "name": "ScriptWorldSystem", "id": @{ScriptWorldSystem}, "kind": "object" },
{ "name": "World", "id": @{World}, "kind": "object", "functions": [
  { "name": "System", "id": @{World:System}, "typeParameters": [ { "name": "T", "constraint": "ScriptWorldSystem" } ], "returns": "T", "pure": true } ] },
{ "name": "StaticMeshComponent", "id": @{StaticMeshComponent}, "kind": "object", "base": "Component" },
{ "name": "ProceduralMeshCapOption", "id": @{ProceduralMeshCapOption}, "kind": "enum", "cases": [ "NoCap", "CreateNewSection", "UseLastSection" ] },
{ "name": "ProceduralMeshTangent", "id": @{ProceduralMeshTangent}, "kind": "struct", "fields": [
  { "name": "Direction", "id": @{ProceduralMeshTangent.direction}, "type": "vec3", "access": "readWrite" },
  { "name": "FlipBitangent", "id": @{ProceduralMeshTangent.flipBitangent}, "type": "bool", "access": "readWrite" } ] },
{ "name": "ProceduralMeshComponent", "id": @{ProceduralMeshComponent}, "kind": "object", "base": "Component", "functions": [
  { "name": "SetMaterial", "id": @{MeshComponent:SetMaterial}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "material", "type": "Soft<MaterialBase>?" } ], "returns": "Result<void>" },
  { "name": "CreateMeshSection", "id": @{ProceduralMeshComponent:ScriptCreateMeshSection}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "positions", "type": "Array<vec3>" }, { "name": "indices", "type": "Array<int32>" }, { "name": "normals", "type": "Array<vec3>" }, { "name": "uvs", "type": "Array<vec2>" }, { "name": "collision", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "UpdateMeshSection", "id": @{ProceduralMeshComponent:ScriptUpdateMeshSection}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "positions", "type": "Array<vec3>" }, { "name": "normals", "type": "Array<vec3>" }, { "name": "uvs", "type": "Array<vec2>" } ], "returns": "Result<void>" },
  { "name": "SetMeshSectionUvs", "id": @{ProceduralMeshComponent:ScriptSetMeshSectionUvs}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "channel", "type": "int32" }, { "name": "uvs", "type": "Array<vec2>" } ], "returns": "Result<void>" },
  { "name": "SetMeshSectionColors", "id": @{ProceduralMeshComponent:ScriptSetMeshSectionColors}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "colors", "type": "Array<Color>" }, { "name": "srgb", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "SetMeshSectionTangents", "id": @{ProceduralMeshComponent:ScriptSetMeshSectionTangents}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "tangents", "type": "Array<ProceduralMeshTangent>" } ], "returns": "Result<void>" },
  { "name": "AddCollisionConvexMesh", "id": @{ProceduralMeshComponent:ScriptAddCollisionConvexMesh}, "parameters": [ { "name": "points", "type": "Array<vec3>" } ], "returns": "Result<void>" },
  { "name": "RecalculateMeshSectionTangents", "id": @{ProceduralMeshComponent:RecalculateMeshSectionTangents}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Result<void>" },
  { "name": "ClearMeshSection", "id": @{ProceduralMeshComponent:ClearMeshSection}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Result<void>" },
  { "name": "ClearAllMeshSections", "id": @{ProceduralMeshComponent:ClearAllMeshSections}, "returns": "Result<void>" },
  { "name": "SetMeshSectionVisible", "id": @{ProceduralMeshComponent:SetMeshSectionVisible}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "visible", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "IsMeshSectionVisible", "id": @{ProceduralMeshComponent:IsMeshSectionVisible}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "bool", "pure": true },
  { "name": "ClearCollisionConvexMeshes", "id": @{ProceduralMeshComponent:ClearCollisionConvexMeshes}, "returns": "Result<void>" },
  { "name": "SetUseComplexAsSimpleCollision", "id": @{ProceduralMeshComponent:SetUseComplexAsSimpleCollision}, "parameters": [ { "name": "enabled", "type": "bool" } ] },
  { "name": "UsesComplexAsSimpleCollision", "id": @{ProceduralMeshComponent:UsesComplexAsSimpleCollision}, "returns": "bool", "pure": true },
  { "name": "SectionFromCollisionFace", "id": @{ProceduralMeshComponent:SectionFromCollisionFace}, "parameters": [ { "name": "face", "type": "int32" } ], "returns": "int32", "pure": true },
  { "name": "NumSections", "id": @{ProceduralMeshComponent:ScriptNumSections}, "returns": "int32", "pure": true },
  { "name": "MeshSectionPositions", "id": @{ProceduralMeshComponent:ScriptMeshSectionPositions}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<vec3>", "pure": true },
  { "name": "MeshSectionIndices", "id": @{ProceduralMeshComponent:ScriptMeshSectionIndices}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<int32>", "pure": true },
  { "name": "MeshSectionNormals", "id": @{ProceduralMeshComponent:ScriptMeshSectionNormals}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<vec3>", "pure": true },
  { "name": "MeshSectionUvs", "id": @{ProceduralMeshComponent:ScriptMeshSectionUvs}, "parameters": [ { "name": "index", "type": "int32" }, { "name": "channel", "type": "int32" } ], "returns": "Array<vec2>", "pure": true },
  { "name": "MeshSectionColors", "id": @{ProceduralMeshComponent:ScriptMeshSectionColors}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<Color>", "pure": true },
  { "name": "MeshSectionTangents", "id": @{ProceduralMeshComponent:ScriptMeshSectionTangents}, "parameters": [ { "name": "index", "type": "int32" } ], "returns": "Array<ProceduralMeshTangent>", "pure": true } ] },
{ "name": "ProceduralMeshSystem", "id": @{ProceduralMeshSystem}, "kind": "object", "base": "ScriptWorldSystem", "functions": [
  { "name": "CreateBox", "id": @{ProceduralMeshSystem:CreateBox}, "parameters": [ { "name": "mesh", "type": "ProceduralMeshComponent?" }, { "name": "section", "type": "int32" }, { "name": "halfExtent", "type": "vec3" }, { "name": "collision", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "CreateGrid", "id": @{ProceduralMeshSystem:CreateGrid}, "parameters": [ { "name": "mesh", "type": "ProceduralMeshComponent?" }, { "name": "section", "type": "int32" }, { "name": "numX", "type": "int32" }, { "name": "numY", "type": "int32" }, { "name": "spacing", "type": "float32" }, { "name": "collision", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "CreateSplitGrid", "id": @{ProceduralMeshSystem:CreateSplitGrid}, "parameters": [ { "name": "mesh", "type": "ProceduralMeshComponent?" }, { "name": "section", "type": "int32" }, { "name": "numX", "type": "int32" }, { "name": "numY", "type": "int32" }, { "name": "spacing", "type": "float32" }, { "name": "collision", "type": "bool" } ], "returns": "Result<void>" },
  { "name": "GridTriangles", "id": @{ProceduralMeshSystem:GridTriangles}, "parameters": [ { "name": "numX", "type": "int32" }, { "name": "numY", "type": "int32" }, { "name": "winding", "type": "bool" } ], "returns": "Array<int32>", "pure": true },
  { "name": "Slice", "id": @{ProceduralMeshSystem:Slice}, "parameters": [ { "name": "mesh", "type": "ProceduralMeshComponent?" }, { "name": "planePosition", "type": "vec3" }, { "name": "planeNormal", "type": "vec3" }, { "name": "createOtherHalf", "type": "bool" }, { "name": "cap", "type": "ProceduralMeshCapOption" }, { "name": "capMaterial", "type": "Soft<MaterialBase>?" } ], "returns": "ProceduralMeshComponent?" },
  { "name": "CopyFromStaticMesh", "id": @{ProceduralMeshSystem:CopyFromStaticMesh}, "parameters": [ { "name": "source", "type": "StaticMeshComponent?" }, { "name": "lod", "type": "int32" }, { "name": "mesh", "type": "ProceduralMeshComponent?" }, { "name": "collision", "type": "bool" } ], "returns": "Result<void>" } ] }
] })";

} // namespace

SystemWarnings::SystemWarnings() noexcept : logs(allocator, Config()), installed(logs) {
    ready = logs.Start() && logs.AddSink(counter);
}

LogSystemConfig SystemWarnings::Config() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Debug;
    return config;
}

uint32 SystemWarnings::Count() noexcept {
    (void)logs.Pump();
    return counter.count;
}

ScriptedMesh::ScriptedMesh(const NamedProgram& used) noexcept
    : types(allocator), modules(types, allocator), program(used), compiled(allocator),
      session(allocator) {
    ready = Prepare();
}

ScriptedMesh::~ScriptedMesh() {
    if (world) {
        CHECK(world->Shutdown());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world));
        }

        world.Reset();
    }

    CHECK(modules.Unregister());
}

bool ScriptedMesh::Prepare() noexcept {
    if (!warnings.ready || !RegisterScriptWorldTypes(modules) ||
        !RegisterProceduralMeshTypes(modules)) {
        return FailWith("register", "types");
    }

    const NamedTypeId named[] = {{"ProceduralMeshCapOption", TypeIdOf<ProceduralMeshCapOption>()}};
    const sparks::BytecodeModule* const module =
        test::script_runtime::CompileProgram(types, allocator, compiled, program, Schema, named);
    StringBuilder<256> reason(allocator);
    if (module == nullptr || !session.AddModule(*module, reason)) {
        return FailWith("module", reason.View());
    }

    const WorldSubsystemType subsystems[] = {ScriptWorldSubsystem::Type(),
                                             PhysicsWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = "ProceduralMeshScript";
    desc.context = {0x504d5343, 1};
    desc.timeStep = {FrameSeconds, 0.25, 8};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.outerSubsystems = {&test::script_world::FindSession, &session};
    auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
    if (!made || !made.Value()->Initialize()) {
        return FailWith("world", "start");
    }

    world = Move(made.Value());
    if (!world->BeginPlay()) {
        return FailWith("world", "play");
    }

    const auto actor = world->SpawnActor<Actor>();
    if (!actor) {
        return FailWith("spawn", ErrorCodeName(actor.Error()));
    }

    const auto mesh = world->AddComponent<ProceduralMeshComponent>(actor.Value());
    const auto source = world->AddComponent<StaticMeshComponent>(actor.Value());
    if (!mesh || !source) {
        return FailWith("spawn", "components");
    }

    component = mesh.Value();
    staticMesh = source.Value();
    return true;
}

bool ScriptedMesh::RunFrames() noexcept {
    for (int frame = 0; frame < StartFrames; ++frame) {
        if (!world->Tick(FrameSeconds)) {
            return false;
        }
    }

    return true;
}

bool ScriptedMesh::Passed(ObjectHandle actor, int32 checks) noexcept {
    const auto fieldIs = [&](StringView name, int64 expected) noexcept {
        return test::script_runtime::IntFieldIs(world->Objects(), world->Access(), allocator, actor,
                                                program.IdOf(name), expected);
    };
    return fieldIs("Checker.Failed", 0) && fieldIs("Checker.Checks", checks);
}

bool ScriptedMesh::Passes(StringView className, int32 checks) noexcept {
    const ObjectHandle actor = Run(className, [](ObjectHandle) noexcept { return true; });
    return !actor.IsNull() && Passed(actor, checks);
}

bool ScriptedMesh::SetObject(ObjectHandle object, StringView name, ObjectHandle target) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    return test::script_runtime::SetFieldValue(world->Objects(), world->Access(), object,
                                               program.IdOf(name), value);
}

bool ScriptedMesh::SetSoft(ObjectHandle object, StringView name, const Guid& asset) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = asset;
    return test::script_runtime::SetFieldValue(world->Objects(), world->Access(), object,
                                               program.IdOf(name), value);
}

bool ScriptedMesh::ReadObject(ObjectHandle object, StringView name, ObjectHandle& out) noexcept {
    const PathStep step{program.IdOf(name)};
    FieldValue value(allocator);
    if (const auto read = PathRead(world->Objects(), world->Access(), object,
                                   PropertyPath{Span<const PathStep>(&step, 1)}, value);
        !read) {
        return FailWith("read", ErrorCodeName(read.Error()));
    }

    out = value.reference;
    return true;
}

} // namespace procedural_mesh_script_test_support
