#include "StateTreeScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <StateTree/Tests/StateTreeEventTestSupport.h>
#include <StateTree/Tests/StateTreePropertyRefTestSupport.h>

// 스크립트가 읽고 쓰는 property ref 시험이다(Docs/Design/StateTree 13.11절, SR7d): 매개변수와 다른
// 노드의 출력 고치기, 없는 자리, event, 컴파일 오류.
namespace rocks::test {

namespace state_tree_script_reference_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using state_tree_fixture::PropertyRefSourceData;
using state_tree_fixture::TestContextValue;
using state_tree_parameter_test::AddGlobals;
using state_tree_parameter_test::BagField;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::BagValue;
using state_tree_parameter_test::MakeBag;
using state_tree_parameter_test::ValueOf;
using Trigger = StateTreeTransitionTrigger;
using TaskData = StateTreeScriptTaskInstanceData;
using ReferenceTable = Array<StateTreeScriptReference>;
using Path = Span<const StateTreeBindingSegment>;

constexpr StringView ProgramText = R"(class Heal : StateTreeScriptTask {
    var Health: int32 = 0;

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        if (ReadReference("Health")) {
            Health = Health + 10;
            if (WriteReference("Health")) {
                Health = 0;
            }
        }
    }
}

class Collect : StateTreeScriptTask {
    var Items: Array<int32> = [];

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        if (ReadReference("Items")) {
            Items.Add(7);
            if (!WriteReference("Items")) {
                Log.Warning("could not store the items");
            }
        }
    }
}

// 상태에 들어가기 전에도 읽는다.
class Weak : StateTreeScriptCondition {
    var Health: int32 = 0;

    override fn ReceiveTestCondition(): Result<bool> {
        return ReadReference("Health") && Health < 20;
    }
}

class Drain : StateTreeScriptEvaluator {
    var Health: int32 = 0;

    override fn ReceiveTick(_: float32) {
        if (ReadReference("Health")) {
            Health = Health - 1;
            if (!WriteReference("Health")) {
                Log.Warning("could not drain");
            }
        }
    }
}

// Seen은 1 = 자리가 있다, 2 = 읽었다, 4 = 썼다의 합이다.
class Peek : StateTreeScriptTask {
    var Health: int32 = 3;
    var Seen: int32 = 0;

    override fn ReceiveTick(_: float32) {
        Seen = 0;
        if (IsReferenceValid("Health")) {
            Seen = Seen + 1;
        }

        if (ReadReference("Health")) {
            Seen = Seen + 2;
        }

        if (WriteReference("Health")) {
            Seen = Seen + 4;
        }
    }
}
)";

constexpr StringView Names[] = {"Heal",         "Collect",     "Weak",          "Drain",
                                "Peek",         "Heal.Health", "Collect.Items", "Weak.Health",
                                "Drain.Health", "Peek.Health", "Peek.Seen"};
constexpr ScriptProgram Program{ProgramText, Names};
constexpr int32 StartHealth = 5;
constexpr int32 HealedOnce = StartHealth + 10;
constexpr int64 SeenNothing = 0;
constexpr int64 SeenReadable = 3;
constexpr int64 SeenAll = 7;
constexpr int SettleTicks = 3;

// Peek의 Health만 형식이 바뀌고 Seen은 그대로다.
constexpr StringView ChangedText = R"(class Heal : StateTreeScriptTask {
    var Health: int32 = 0;
}

class Collect : StateTreeScriptTask {
    var Items: Array<int32> = [];
}

class Weak : StateTreeScriptCondition {
    var Health: int32 = 0;
}

class Drain : StateTreeScriptEvaluator {
    var Health: int32 = 0;
}

class Peek : StateTreeScriptTask {
    var Health: float32 = 0.0;
    var Seen: int32 = 0;

    override fn ReceiveTick(_: float32) {
        Seen = 0;
        if (IsReferenceValid("Health")) {
            Seen = Seen + 1;
        }

        if (ReadReference("Health")) {
            Seen = Seen + 2;
        }

        if (WriteReference("Health")) {
            Seen = Seen + 4;
        }
    }
}
)";

// table에 name을 더한다.
bool AddReference(ExecScene& exec, ReferenceTable& table, StringView name,
                  const StateTreeParameterRef& reference) noexcept {
    return AddEntry(exec, table, name,
                    [&](StateTreeScriptReference& entry) noexcept { entry.ref = reference; });
}

// source의 from을 노드 node의 index번째 ref에 묶는다. Data는 node의 instance 형식이다.
template <class Data>
bool Point(ExecScene& exec, const Guid& source, Path from, const Guid& node,
           int32 index = 0) noexcept {
    const StateTreeBindingSegment to[] = {FieldSegment<Data>(exec, "references", index),
                                          FieldSegment<StateTreeScriptReference>(exec, "ref")};
    return state_tree_binding_test::Bind(exec.scene, exec.tree, source, from, node, Path(to));
}

template <class Data>
bool PointToGlobals(ExecScene& exec, const Guid& globals, const Guid& node,
                    int32 index = 0) noexcept {
    const StateTreeBindingSegment from[] = {BagValue()};
    return Point<Data>(exec, globals, Path(from), node, index);
}

} // namespace

// 매개변수를 고치면 그 자리에 바로 있다. 뒤의 노드가 새 값을 읽는다.
TEST(StateTreeScriptReferences_ReadAndWrite) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptTaskTree tree(Program, "Heal");
    REQUIRE(tree.ready);
    const Guid globals = AddGlobals(tree, StartHealth);
    StateTreeScriptTaskNode* const second = AddScriptTask(tree, tree.act, Program, "Heal");
    REQUIRE(second != nullptr);
    for (StateTreeScriptTaskNode* const task : {tree.task, second}) {
        REQUIRE(AddReference(tree, task->instance.references, "Health",
                             StateTreeParameterRef::To<int32>()));
        REQUIRE(PointToGlobals<TaskData>(tree, globals, task->id));
    }

    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(ValueOf(run.exec.data.GlobalParameters()) == HealedOnce + 10);
    // 쓴 뒤 필드를 바꿔도 자리는 그대로다.
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Heal.Health", 0));
    CHECK(logs.Warnings() == 0);
}

// 다른 노드의 출력을 고친다. 배열은 통째로 오간다.
TEST(StateTreeScriptReferences_NodeOutputs) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptTaskTree tree(Program, "Collect");
    REQUIRE(tree.ready);
    PropertyRefSourceData values(tree.scene.env.allocator);
    values.result = StartHealth;
    REQUIRE(values.counts.TryPushBack(1) && values.counts.TryPushBack(2));
    const Guid source = state_tree_property_ref_test::AddRefTask(tree, tree.root, "Source", values);
    StateTreeScriptTaskNode* const heal = AddScriptTask(tree, tree.act, Program, "Heal");
    REQUIRE(source != Guid{} && heal != nullptr);
    REQUIRE(AddReference(tree, tree.task->instance.references, "Items",
                         StateTreeParameterRef::To<Array<int32>>()));
    REQUIRE(AddReference(tree, heal->instance.references, "Health",
                         StateTreeParameterRef::To<int32>()));
    const StateTreeBindingSegment counts[] = {FieldSegment<PropertyRefSourceData>(tree, "counts")};
    const StateTreeBindingSegment result[] = {FieldSegment<PropertyRefSourceData>(tree, "result")};
    REQUIRE(Point<TaskData>(tree, source, Path(counts), tree.task->id));
    REQUIRE(Point<TaskData>(tree, source, Path(result), heal->id));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    const auto* const written = run.DataOf<PropertyRefSourceData>(source);
    REQUIRE(written != nullptr);
    CHECK(written->result == HealedOnce);
    REQUIRE(written->counts.Size() == 3);
    CHECK(written->counts[0] == 1 && written->counts[2] == 7);
    CHECK(logs.Warnings() == 0);
}

// 고르는 중인 상태의 condition과 evaluator도 읽고 쓴다.
TEST(StateTreeScriptReferences_OtherNodes) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle low = tree.Child(tree.root, "Low");
    const ObjectHandle high = tree.Child(tree.root, "High");
    REQUIRE(!tree.Task(low, "L").IsNull() && !tree.Task(high, "H").IsNull());
    const Guid globals = AddGlobals(tree, 21);
    const ObjectHandle condition = tree.scene.Node<StateTreeScriptConditionNode>(tree.tree, "Weak");
    auto* const weak = tree.Get<StateTreeScriptConditionNode>(condition);
    REQUIRE(weak != nullptr && tree.scene.AddEnterCondition(low, condition));
    const ObjectHandle evaluator =
        tree.scene.Node<StateTreeScriptEvaluatorNode>(tree.tree, "Drain");
    auto* const drain = tree.Get<StateTreeScriptEvaluatorNode>(evaluator);
    REQUIRE(drain != nullptr && tree.scene.Add(tree.tree, &StateTree::evaluators, evaluator));
    weak->scriptClass = ClassRef<StateTreeScriptCondition>(Program.ClassId("Weak"));
    drain->scriptClass = ClassRef<StateTreeScriptEvaluator>(Program.ClassId("Drain"));
    const StateTreeParameterRef health = StateTreeParameterRef::To<int32>();
    REQUIRE(AddReference(tree, weak->instance.references, "Health", health));
    REQUIRE(AddReference(tree, drain->instance.references, "Health", health));
    REQUIRE(PointToGlobals<StateTreeScriptTestInstanceData>(tree, globals, weak->id));
    REQUIRE(PointToGlobals<StateTreeScriptNodeInstanceData>(tree, globals, drain->id));
    REQUIRE(!tree.Goto(high, Trigger::OnTick, low).IsNull());
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(ValueOf(run.exec.data.GlobalParameters()) == 20);
    CHECK(run.exec.ActiveIs("Root.High"));
    run.Ticks(1);
    CHECK(ValueOf(run.exec.data.GlobalParameters()) == 19);
    CHECK(run.exec.ActiveIs("Root.Low"));
    CHECK(logs.Warnings() == 0);
}

// 묶지 않은 선택 ref는 알리지 않고 거짓이다. 없는 이름은 부를 때마다 알린다.
TEST(StateTreeScriptReferences_Unavailable) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    {
        ScriptTaskTree tree(Program, "Peek");
        REQUIRE(tree.ready);
        REQUIRE(AddReference(tree, tree.task->instance.references, "Health",
                             StateTreeParameterRef::ToOptional<int32>()));
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        run.Ticks(1);
        CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Peek.Seen", SeenNothing));
        CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Peek.Health", 3));
        CHECK(logs.Warnings() == 0);
    }

    ScriptTaskTree tree(Program, "Peek");
    REQUIRE(tree.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(1);
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Peek.Seen", SeenNothing));
    const StringView missing = "script node Subject has no reference named Health";
    const StringView expected[] = {missing, missing, missing};
    CHECK(LoggedExactly(logs, expected));
}

// 상태를 고르게 한 event는 읽기만 한다. 쓰기는 알리고 거짓이다.
TEST(StateTreeScriptReferences_Event) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle act = tree.Child(tree.root, "Act");
    const ObjectHandle idle = tree.Child(tree.root, "Idle");
    StateTreeScriptTaskNode* const task = AddScriptTask(tree, act, Program, "Peek");
    REQUIRE(task != nullptr && !tree.Task(idle, "I").IsNull());
    REQUIRE(!tree.Goto(idle, Trigger::OnTick, act).IsNull());
    REQUIRE(AddReference(tree, task->instance.references, "Health",
                         StateTreeParameterRef::To<int32>()));
    const Guid other = scene.tags.Id("Other");
    const TypeId payload = GeneratedType<TestContextValue>::Id();
    REQUIRE(state_tree_event_test::RequireEvent(tree, act,
                                                state_tree_event_test::EventDesc(other, payload)));
    const StateTreeBindingSegment value[] = {state_tree_event_test::PayloadSegment(tree, payload),
                                             FieldSegment<TestContextValue>(tree, "value")};
    const Guid source = StateTreeEventSourceId(state_tree_event_test::StateId(tree, act));
    REQUIRE(Point<TaskData>(tree, source, Path(value), task->id));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(run.exec.ActiveIs("Root.Idle"));
    REQUIRE(state_tree_event_test::Send(tree, run.exec.context, other, StartHealth));
    run.Ticks(1);
    REQUIRE(run.exec.ActiveIs("Root.Act"));
    run.Ticks(1);
    const ObjectHandle object = run.ObjectOf(task->id);
    CHECK(scene.IntIs(object, "Peek.Health", StartHealth));
    CHECK(scene.IntIs(object, "Peek.Seen", SeenReadable));
    const StringView expected[] = {
        "script node Peek could not write reference Health: Unsupported"};
    CHECK(LoggedExactly(logs, expected));
}

// 다시 적용한 스크립트에서 필드의 형식이 바뀌면 부를 때마다 알리고 거짓이다. 자리는 그대로 있다.
TEST(StateTreeScriptReferences_ReappliedClass) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptTaskTree tree(Program, "Peek");
    REQUIRE(tree.ready);
    const Guid globals = AddGlobals(tree, StartHealth);
    REQUIRE(AddReference(tree, tree.task->instance.references, "Health",
                         StateTreeParameterRef::To<int32>()));
    REQUIRE(PointToGlobals<TaskData>(tree, globals, tree.task->id));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(1);
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Peek.Seen", SeenAll));
    CHECK(logs.Warnings() == 0);

    REQUIRE(scene.Reapply(ChangedText));
    run.Ticks(1);
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Peek.Seen", 1));
    CHECK(ValueOf(run.exec.data.GlobalParameters()) == StartHealth);
    const StringView expected[] = {
        "script node Subject could not read reference Health: TypeMismatch",
        "script node Subject could not write reference Health: TypeMismatch"};
    CHECK(LoggedExactly(logs, expected));
}

// 이름과 형식을 실행 중에 바꾸는 binding은 컴파일하지 않는다. ref를 묶은 것으로도 치지 않는다.
TEST(StateTreeScriptReferences_BoundName) {
    for (const bool refToo : {false, true}) {
        Logs logs;
        ScriptTaskTree tree(Program, "Peek");
        REQUIRE(tree.ready);
        const BagMember members[] = {{"Health", PropertyBagPropertyType::Int32},
                                     {"Label", PropertyBagPropertyType::String}};
        StateTree* const asset = tree.Get<StateTree>(tree.tree);
        REQUIRE(asset != nullptr && MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator,
                                            members, asset->parameters));
        const Guid globals = tree.scene.NextId();
        asset->parametersId = globals;
        REQUIRE(AddReference(tree, tree.task->instance.references, "Health",
                             StateTreeParameterRef::To<int32>()));
        const StateTreeBindingSegment from[] = {state_tree_binding_test::Segment(BagField(1))};
        const StateTreeBindingSegment to[] = {FieldSegment<TaskData>(tree, "references", 0),
                                              FieldSegment<StateTreeScriptReference>(tree, "name")};
        REQUIRE(state_tree_binding_test::Bind(tree.scene, tree.tree, globals, Path(from),
                                              tree.task->id, Path(to)));
        REQUIRE(!refToo || PointToGlobals<TaskData>(tree, globals, tree.task->id));
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Contains(refToo ? "binding to its references that does not bind one reference"
                                   : "reference Health is expected to have a"));
    }
}

// 이름표가 틀리면 컴파일하지 않는다. 묶었는지는 원소마다 본다.
TEST(StateTreeScriptReferences_CompileErrors) {
    struct Entry {
        StringView name;
        StateTreeParameterRef reference;
    };

    struct Case {
        Entry entries[2];
        // 전역 매개변수에 묶을 ref의 수다(앞에서부터).
        int32 bound;
        bool inputToo;
        // 비면 컴파일한다.
        StringView error;
    };

    const StateTreeParameterRef whole = StateTreeParameterRef::To<int32>();
    const StateTreeParameterRef optional = StateTreeParameterRef::ToOptional<int32>();
    const Case cases[] = {
        {{{"Health", whole}, {"Seen", whole}}, 2, false, ""},
        {{{"Health", whole}, {"Seen", optional}}, 1, false, ""},
        {{{"Health", whole}, {"Seen", whole}}, 1, false, "reference Seen is expected to have a"},
        {{{"Health", whole}, {"", whole}}, 2, false, "has a reference without a name"},
        {{{"Health", whole}, {"Health", whole}}, 2, false, "more than one reference named Health"},
        {{{"Health", whole}, {"health", whole}},
         2,
         false,
         "can't hold a value for reference health"},
        {{{"Health", StateTreeParameterRef{}}, {"Seen", optional}},
         0,
         false,
         "has a reference Health without a type"},
        {{{"Seen", whole}, {"Health", whole}}, 2, true, "Health in both its references and its"}};
    for (const Case& entry : cases) {
        Logs logs;
        ScriptTaskTree tree(Program, "Peek");
        REQUIRE(tree.ready);
        const Guid globals = AddGlobals(tree, StartHealth);
        for (const Entry& reference : entry.entries) {
            REQUIRE(AddReference(tree, tree.task->instance.references, reference.name,
                                 reference.reference));
        }

        for (int32 index = 0; index < entry.bound; ++index) {
            REQUIRE(PointToGlobals<TaskData>(tree, globals, tree.task->id, index));
        }

        const IntMember inputs[] = {{"Health", 1}};
        REQUIRE(!entry.inputToo || MakeIntBag(tree, inputs, tree.task->instance.inputs));
        const bool accepted = entry.error.IsEmpty();
        CHECK((tree.Build().Get() != nullptr) == accepted);
        CHECK(accepted ? logs.Errors() == 0 : logs.Contains(entry.error));
    }
}

// 필드의 형식이 다르면, 등록된 클래스는 컴파일이 막고 아니면 객체를 만들 때 실패한다.
TEST(StateTreeScriptReferences_FieldType) {
    constexpr StringView Reason = "can't connect Health to the field of its script class";
    for (const bool registered : {false, true}) {
        Logs logs;
        ScriptScene scene(Program);
        REQUIRE(scene.ready);
        ScriptTaskTree tree(Program, "Peek");
        REQUIRE(tree.ready);
        REQUIRE(AddReference(tree, tree.task->instance.references, "Health",
                             StateTreeParameterRef::ToOptional<float>()));
        UniquePtr<RegisteredScripts> scripts;
        if (registered) {
            auto made =
                UniquePtr<RegisteredScripts>::TryMake(tree.scene.env.allocator, tree, Program);
            REQUIRE(made && made.Value()->ready);
            scripts = Move(made.Value());
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        CHECK((templ.Get() != nullptr) == !registered);
        if (!registered) {
            REQUIRE(templ.Get() != nullptr);
            ScriptRun run(templ, scene);
            CHECK(run.Start() == StateTreeRunStatus::Running);
            run.Ticks(SettleTicks);
            CHECK(run.exec.ActiveIs("Root.Failed"));
        }

        CHECK(logs.Contains(Reason));
    }
}

} // namespace state_tree_script_reference_tests_file

} // namespace rocks::test
