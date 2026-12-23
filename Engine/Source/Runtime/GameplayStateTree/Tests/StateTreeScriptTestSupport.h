#pragma once

#include "StateTreeTaskTestSupport.h"

#include "../Private/Script/StateTreeScriptInstance.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Ai/AiModule.h>
#include <GameplayStateTree/GameplayStateTreeModule.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeInstanceData.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeInstanceData.h>
#include <GameplayStateTree/Script/StateTreeScriptTask.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTask.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskInstanceData.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskInstanceData.h>
#include <GameplayStateTree/Script/StateTreeScriptTransition.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskNode.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <StateTree/StateTreeModule.h>
#include <StateTree/StateTreeTypes.generated.h>
#include <StateTree/Tests/StateTreeTagTestSupport.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.h>
#include <World/World.h>

// 스크립트 노드 시험의 공용 도움이다(Docs/Design/StateTree 13.10절, SR7b): Sparks 프로그램을 붙인
// World(ScriptScene), 그 World에서 도는 실행(ScriptRun), 트리의 Registry에 같은 클래스를 등록하는
// 것(RegisteredScripts).
namespace rocks::gameplay_state_tree_test {

using test::script_runtime::FailWith;
using test::script_world::Logs;

// WorldDesc::context의 앞 칸이다. 뒤 칸은 World마다 늘려 살아 있는 World끼리 겹치지 않는다.
inline constexpr uint64 ScriptSceneContext = 0x53545343ull;
inline constexpr usize ScriptSchemaBytes = 20480;
inline constexpr usize ScriptManifestBytes = 16384;
// 클래스와 필드의 안정 ID는 이름표의 순서로 준다.
inline constexpr uint64 FirstScriptId = 0xc01;
inline uint32 scriptScenesMade = 0;

inline constexpr StringView ScriptNodeSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "AiController", "id": @{AiController}, "kind": "object" },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "StateTreeRunStatus", "id": @{StateTreeRunStatus}, "kind": "enum", "cases": [ "Running", "Stopped", "Succeeded", "Failed", "Unset" ] },
{ "name": "StateTreeStateChangeType", "id": @{StateTreeStateChangeType}, "kind": "enum", "cases": [ "None", "Changed", "Sustained" ] },
{ "name": "StateTreeTransitionPriority", "id": @{StateTreeTransitionPriority}, "kind": "enum", "cases": [ "None", "Low", "Normal", "Medium", "High", "Critical" ] },
{ "name": "StateTreeScriptTransition", "id": @{StateTreeScriptTransition}, "kind": "struct", "fields": [
  { "name": "ChangeType", "id": @{StateTreeScriptTransition.changeType}, "type": "StateTreeStateChangeType", "access": "read" },
  { "name": "CurrentRunStatus", "id": @{StateTreeScriptTransition.currentRunStatus}, "type": "StateTreeRunStatus", "access": "read" },
  { "name": "Priority", "id": @{StateTreeScriptTransition.priority}, "type": "StateTreeTransitionPriority", "access": "read" } ] },
{ "name": "StateTreeScriptNodeBase", "id": @{StateTreeScriptNodeBase}, "kind": "object", "functions": [
  { "name": "SendEvent", "id": @{StateTreeScriptNodeBase:SendEvent}, "parameters": [ { "name": "tag", "type": "Tag?" } ] },
  { "name": "SendEventWithOrigin", "id": @{StateTreeScriptNodeBase:SendEventWithOrigin}, "parameters": [ { "name": "tag", "type": "Tag?" }, { "name": "origin", "type": "string" } ] },
  { "name": "RequestTransition", "id": @{StateTreeScriptNodeBase:RequestTransition}, "parameters": [ { "name": "link", "type": "string" }, { "name": "priority", "type": "StateTreeTransitionPriority" } ] },
  { "name": "ReadReference", "id": @{StateTreeScriptNodeBase:ReadReference}, "parameters": [ { "name": "name", "type": "string" } ], "returns": "bool" },
  { "name": "WriteReference", "id": @{StateTreeScriptNodeBase:WriteReference}, "parameters": [ { "name": "name", "type": "string" } ], "returns": "bool" },
  { "name": "IsReferenceValid", "id": @{StateTreeScriptNodeBase:IsReferenceValid}, "parameters": [ { "name": "name", "type": "string" } ], "returns": "bool" },
  { "name": "OwnerActor", "id": @{StateTreeScriptNodeBase:OwnerActor}, "returns": "Actor?" },
  { "name": "OwnerController", "id": @{StateTreeScriptNodeBase:OwnerController}, "returns": "AiController?" } ] },
{ "name": "StateTreeScriptTask", "id": @{StateTreeScriptTask}, "kind": "object", "base": "StateTreeScriptNodeBase", "scriptExtensible": true, "functions": [
  { "name": "ReceiveEnterState", "id": @{StateTreeScriptTask:ReceiveEnterState}, "overridable": true, "parameters": [ { "name": "transition", "type": "StateTreeScriptTransition" } ] },
  { "name": "ReceiveExitState", "id": @{StateTreeScriptTask:ReceiveExitState}, "overridable": true, "parameters": [ { "name": "transition", "type": "StateTreeScriptTransition" } ] },
  { "name": "ReceiveStateCompleted", "id": @{StateTreeScriptTask:ReceiveStateCompleted}, "overridable": true, "parameters": [ { "name": "completionStatus", "type": "StateTreeRunStatus" } ] },
  { "name": "ReceiveTick", "id": @{StateTreeScriptTask:ReceiveTick}, "overridable": true, "parameters": [ { "name": "deltaSeconds", "type": "float32" } ] },
  { "name": "FinishTask", "id": @{StateTreeScriptTask:FinishTask}, "parameters": [ { "name": "success", "type": "bool" } ] },
  { "name": "ReceiveDelegate", "id": @{StateTreeScriptTask:ReceiveDelegate}, "overridable": true, "parameters": [ { "name": "name", "type": "string" } ] },
  { "name": "BroadcastDelegate", "id": @{StateTreeScriptTask:BroadcastDelegate}, "parameters": [ { "name": "name", "type": "string" } ] } ] },
{ "name": "StateTreeScriptCondition", "id": @{StateTreeScriptCondition}, "kind": "object", "base": "StateTreeScriptNodeBase", "scriptExtensible": true, "functions": [
  { "name": "ReceiveTestCondition", "id": @{StateTreeScriptCondition:ReceiveTestCondition}, "overridable": true, "returns": "Result<bool>" } ] },
{ "name": "StateTreeScriptConsideration", "id": @{StateTreeScriptConsideration}, "kind": "object", "base": "StateTreeScriptNodeBase", "scriptExtensible": true, "functions": [
  { "name": "ReceiveGetScore", "id": @{StateTreeScriptConsideration:ReceiveGetScore}, "overridable": true, "returns": "Result<float32>" } ] },
{ "name": "StateTreeScriptEvaluator", "id": @{StateTreeScriptEvaluator}, "kind": "object", "base": "StateTreeScriptNodeBase", "scriptExtensible": true, "functions": [
  { "name": "ReceiveTreeStart", "id": @{StateTreeScriptEvaluator:ReceiveTreeStart}, "overridable": true },
  { "name": "ReceiveTreeStop", "id": @{StateTreeScriptEvaluator:ReceiveTreeStop}, "overridable": true },
  { "name": "ReceiveTick", "id": @{StateTreeScriptEvaluator:ReceiveTick}, "overridable": true, "parameters": [ { "name": "deltaSeconds", "type": "float32" } ] } ] }
] })";

// Sparks 프로그램 하나다. names는 클래스와 "클래스.필드"의 이름 모두다.
struct ScriptProgram {
    StringView text;
    Span<const StringView> names;
    // 만들지 못할 클래스다. 비었으면 없다. 필드 초기화를 그 클래스의 함수 Boom으로 바꾼다. 필드
    // 초기값은 상수뿐이라 Sparks 소스로는 실패시킬 수 없다.
    StringView faulty{};

    // name(클래스나 필드)의 안정 ID다. 없으면 빈 ID다.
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

// program을 types의 형식으로 컴파일한다. 실패하면 null이다.
inline const sparks::BytecodeModule* CompileScript(TypeRegistry& types, Allocator& allocator,
                                                   test::script_runtime::Compiled& compiled,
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
    const test::script_runtime::NamedTypeId named[] = {
        {"StateTreeRunStatus", TypeIdOf<StateTreeRunStatus>()},
        {"StateTreeStateChangeType", TypeIdOf<StateTreeStateChangeType>()},
        {"StateTreeTransitionPriority", TypeIdOf<StateTreeTransitionPriority>()},
        {"StateTreeScriptTransition", TypeIdOf<StateTreeScriptTransition>()}};
    StringBuilder<ScriptSchemaBytes> schema(allocator);
    if (manifest.HasFailed() ||
        !test::script_runtime::ExpandSchema(types, named, ScriptNodeSchema, schema)) {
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

// 프로그램을 붙이고 BeginPlay까지 한 World 하나다. objects는 World와 그 객체의 allocator다.
struct ScriptScene {
    explicit ScriptScene(const ScriptProgram& used, Allocator* objects = nullptr) noexcept
        : program(used), worldAllocator(objects != nullptr ? *objects : allocator),
          types(allocator), modules(types, allocator), names(allocator), compiled(allocator),
          rebuilt(allocator), session(allocator), reason(allocator) {
        ready = Open();
    }

    ~ScriptScene() {
        if (world) {
            CHECK(world->Shutdown());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world));
            }

            world.Reset();
        }

        CHECK(modules.Unregister());
        CHECK(names.Shutdown());
    }

    bool Open() noexcept {
        if (!tags.built || !names.Initialize() || !RegisterScriptWorldTypes(modules) ||
            !RegisterStateTreeTypes(modules) || !RegisterAiTypes(modules) ||
            !RegisterGameplayStateTreeTypes(modules)) {
            return FailWith("register", "types");
        }

        module = CompileScript(types, allocator, compiled, program);
        if (module == nullptr) {
            return false;
        }

        if (!program.faulty.IsEmpty()) {
            StringBuilder<64> boom(allocator);
            boom.Append(program.faulty).Append(".Boom");
            auto& classes = const_cast<sparks::BytecodeModule*>(module)->classes;
            classes[test::script_runtime::ClassNamed(*module, program.faulty)].initializer =
                test::script_runtime::FunctionNamed(*module, boom.View());
        }

        if (!session.AddModule(*module, reason)) {
            return FailWith("module", reason.View());
        }

        static const WorldSubsystemType Subsystems[] = {ScriptWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ScriptNodes";
        desc.context = {ScriptSceneContext, ++scriptScenesMade};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.objects.names = &names;
        desc.subsystems = Subsystems;
        desc.outerSubsystems = {&test::script_world::FindSession, &session};
        desc.kind = WorldKind::Game;
        desc.tags = &tags.dictionary;
        auto made = UniquePtr<World>::TryMake(allocator, worldAllocator, types, desc);
        if (!made) {
            return FailWith("world", ErrorCodeName(made.Error()));
        }

        world = Move(made.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "start");
        }

        auto spawned = world->SpawnActor<Actor>();
        owner = spawned ? spawned.Value() : ObjectHandle{};
        return !owner.IsNull();
    }

    // text로 다시 컴파일한 프로그램을 적용한다. 이름표는 같아야 한다.
    bool Reapply(StringView text) noexcept {
        const ScriptProgram next{text, program.names};
        auto made = UniquePtr<test::script_runtime::Compiled>::TryMake(allocator, allocator);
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

    void Frames(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(world->Tick(FrameSeconds));
        }
    }

    bool Alive(ObjectHandle object) noexcept {
        return world->Objects().DescribeOuter(world->Access(), object).IsOk();
    }

    ObjectHandle OuterOf(ObjectHandle object) noexcept {
        auto outer = world->Objects().GetOuter(world->Access(), object);
        return outer ? outer.Value() : ObjectHandle{};
    }

    // object의 int32 필드 name("클래스.필드")이 expected인지다.
    bool IntIs(ObjectHandle object, StringView name, int64 expected) noexcept {
        const PathStep step{program.IdOf(name)};
        FieldValue value(allocator);
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        if (!read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            StringBuilder<64> text(allocator);
            text.AppendFormat("{}", value.signedInteger);
            return FailWith("value", text.View());
        }

        return true;
    }

    bool SetInt(ObjectHandle object, StringView name, int32 number) noexcept {
        const PathStep step{program.IdOf(name)};
        FieldValue value(allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        return PathWrite(world->Objects(), world->Access(), object,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsOk();
    }

    SystemAllocator allocator;
    // World가 빌린다. 태그 이름은 Game·Game.Mode·Game.Mode.Fight·Other다.
    state_tree_tag_test::TestDictionary tags;
    ScriptProgram program;
    Allocator& worldAllocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    test::script_runtime::Compiled compiled;
    // 다시 적용한 것들이다. session이 가리키므로 끝까지 둔다.
    Array<UniquePtr<test::script_runtime::Compiled>> rebuilt;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    ObjectHandle owner;
    bool ready = false;
};

// scene의 World에서 owner로 도는 실행 하나다. scene보다 먼저 없앤다.
struct ScriptRun {
    ScriptRun(SharedPtr<const StateTreeTemplate> templ, ScriptScene& scene) noexcept
        : access(*scene.world, scene.owner),
          exec(Move(templ), scene.allocator, &scene.tags.dictionary) {
        exec.context.SetObjectAccess(&access);
    }

    StateTreeRunStatus Start() noexcept {
        return exec.ready ? exec.context.Start() : StateTreeRunStatus::Failed;
    }

    void Ticks(int count) noexcept {
        for (int index = 0; index < count; ++index) {
            static_cast<void>(exec.context.Tick(static_cast<float>(FrameSeconds)));
        }
    }

    // 노드 id의 instance data다. 그 상태가 활성이 아니면 null이다.
    template <class T>
    T* DataOf(const Guid& id) noexcept {
        const StateTreeRuntimeNode& node =
            state_tree_binding_test::NodeOf(*exec.data.Template(), id);
        return static_cast<T*>(exec.data.GetMutable(node.InstanceDataHandle()));
    }

    // 스크립트 task의 객체다. 없으면 null이다. evaluator는 Data가
    // StateTreeScriptNodeInstanceData다.
    template <class Data = StateTreeScriptTaskInstanceData>
    ObjectHandle ObjectOf(const Guid& id) noexcept {
        const auto* const data = DataOf<Data>(id);
        return data != nullptr && data->object ? data->object->Handle() : ObjectHandle{};
    }

    // 전역 매개변수 Value를 바꾼다.
    bool SetValue(ExecScene& scene, int32 value) noexcept {
        PropertyBag bag;
        return state_tree_parameter_test::MakeValueBag(scene, value, bag) &&
               exec.context.SetGlobalParameters(bag).IsOk();
    }

    StateTreeWorldAccess access;
    ExecRun exec;
};

// tree의 Registry에도 프로그램의 클래스를 등록해 컴파일이 필드를 볼 수 있게 한다. tree보다 먼저,
// 그 template보다 늦게 없앤다.
struct RegisteredScripts {
    RegisteredScripts(ActorTree& tree, const ScriptProgram& program) noexcept
        : compiled(allocator), runtime(allocator, tree.scene.registry, tree.scene.access) {
        const sparks::BytecodeModule* const module =
            CompileScript(tree.scene.registry.Types(), allocator, compiled, program);
        if (module == nullptr) {
            return;
        }

        StringBuilder<256> reason(allocator);
        auto added = runtime.AddModule(*module, reason);
        ready = added && runtime.RegisterClasses(*added.Value(), reason);
        if (!ready) {
            FailWith("register", reason.View());
        }
    }

    ~RegisteredScripts() {
        CHECK(runtime.UnregisterClasses());
    }

    SystemAllocator allocator;
    test::script_runtime::Compiled compiled;
    ScriptRuntime runtime;
    bool ready = false;
};

struct IntMember {
    const char* name;
    int32 value;
};

// int32 멤버만 있는 묶음이다. index번째 멤버의 서술 id는 BagField(index)다.
template <usize N>
bool MakeIntBag(ExecScene& exec, const IntMember (&members)[N], PropertyBag& out) noexcept {
    BagMember descs[N];
    for (usize index = 0; index < N; ++index) {
        descs[index] = {members[index].name, PropertyBagPropertyType::Int32};
    }

    if (!MakeBag(exec.scene.registry.Types(), exec.scene.env.allocator, descs, out)) {
        return false;
    }

    for (const IntMember& member : members) {
        if (!out.SetInt64(StringView(member.name), member.value)) {
            return false;
        }
    }

    return true;
}

// 전역 매개변수 Value를 노드 node의 묶음 inputs의 index번째 멤버에 잇는다. Data는 instance
// 형식이다.
template <class Data>
bool FeedScriptInput(ExecScene& exec, const Guid& parameters, const Guid& node,
                     usize index) noexcept {
    const StateTreeBindingSegment from[] = {state_tree_parameter_test::BagValue()};
    const StateTreeBindingSegment to[] = {
        FieldSegment<Data>(exec, "inputs"),
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(index))};
    return state_tree_binding_test::Bind(exec.scene, exec.tree, parameters,
                                         Span<const StateTreeBindingSegment>(from), node,
                                         Span<const StateTreeBindingSegment>(to));
}

// 스크립트 노드 source의 outputs의 index번째 멤버를 target에 잇는다. Data는 source의 instance
// 형식이다.
template <class Data>
bool FeedFromOutput(ExecScene& exec, const Guid& source, usize index, const Guid& target,
                    Span<const StateTreeBindingSegment> to) noexcept {
    const StateTreeBindingSegment from[] = {
        FieldSegment<Data>(exec, "outputs"),
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(index))};
    return state_tree_binding_test::Bind(exec.scene, exec.tree, source,
                                         Span<const StateTreeBindingSegment>(from), target, to);
}

// Warning 이상 기록이 차례로 expected의 글을 담은 그것들뿐인지다. 스크립트의 Log.Warning도 여기
// 든다.
template <usize N>
bool LoggedExactly(Logs& logs, const StringView (&expected)[N]) noexcept {
    const uint32 count = logs.Warnings();
    for (usize index = 0; index < N; ++index) {
        const char* const text =
            index < count ? test::script_world::CapturedWarnings.messages[index] : "(none)";
        if (StringView(text).Find(expected[index], StringComparison::CaseSensitive) ==
            StringView::NotFound) {
            return FailWith("log", StringView(text));
        }
    }

    return count == N || FailWith("extra log", test::script_world::CapturedWarnings.messages[N]);
}

// text를 담은 기록 수다.
inline uint32 CountLogs(Logs& logs, StringView text) noexcept {
    const uint32 count = logs.Warnings();
    uint32 found = 0;
    for (uint32 index = 0; index < count; ++index) {
        const StringView message(test::script_world::CapturedWarnings.messages[index]);
        found +=
            message.Find(text, StringComparison::CaseSensitive) != StringView::NotFound ? 1 : 0;
    }

    return found;
}

// state에 className으로 도는 스크립트 task를 더한다. 실패하면 null이다.
inline StateTreeScriptTaskNode* AddScriptTask(ExecScene& exec, ObjectHandle state,
                                              const ScriptProgram& program,
                                              StringView className) noexcept {
    const ObjectHandle node = exec.scene.Node<StateTreeScriptTaskNode>(exec.tree, className);
    auto* const task = exec.Get<StateTreeScriptTaskNode>(node);
    if (task == nullptr || !exec.scene.AddTask(state, node)) {
        return nullptr;
    }

    task->scriptClass = ClassRef<StateTreeScriptTask>(program.ClassId(className));
    return task;
}

// 이름표 table 끝에 name을 더하고 나머지는 fill(entry)이 채운다.
template <class Entry, class Fill>
bool AddEntry(ExecScene& exec, Array<Entry>& table, StringView name, Fill&& fill) noexcept {
    Entry entry(exec.scene.env.allocator);
    fill(entry);
    return entry.name.TryAppend(name).IsOk() && table.TryPushBack(Move(entry)).IsOk();
}

// 스크립트 task 하나가 도는 TaskTree다.
struct ScriptTaskTree : TaskTree<StateTreeScriptTaskNode> {
    ScriptTaskTree(const ScriptProgram& program, StringView className) noexcept
        : TaskTree(TypeId{}) {
        if (task != nullptr) {
            task->scriptClass = ClassRef<StateTreeScriptTask>(program.ClassId(className));
        }
    }
};

} // namespace rocks::gameplay_state_tree_test
