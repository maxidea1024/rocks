#include "StateTreeParameterRefTestSupport.h"

#include <Base/InitializerList.h>

// 매개변수에 든 ref의 실행 시험이다(Docs/Design/StateTree 8.7절, SR4c2b): 부르는 상태마다 다른
// 자리, 여러 frame을 거친 자리, 고르는 동안, 묶이지 않은 ref, event.
namespace rocks::test {

namespace state_tree_parameter_ref_tests_file {

namespace {

using namespace state_tree_parameter_ref_test;
using Trigger = StateTreeTransitionTrigger;

constexpr int32 WrittenValue = 42;
constexpr int32 EventValue = 7;
// 짧은 문자열 버퍼를 넘는 글이다.
constexpr StringView GlobalText =
    "global parameter text that is longer than any inline string buffer in the engine";
constexpr StringView WrittenText =
    "text written through a parameter reference, longer than any inline string buffer as well";
constexpr uint32 MaxVisits = 4;
constexpr const char* CycleTemplate =
    "State Tree ({Asset}) property reference {Index} refers back to itself";

// 상태에 들어갈 때마다(condition이면 판정마다) ref count로 읽고 쓴 결과다.
struct Visits {
    struct Visit {
        bool bound = false;
        // GetMutablePtr가 주소를 주었는지다.
        bool address = false;
        int32 value = -1;
        ErrorCode read = ErrorCode::None;
        ErrorCode write = ErrorCode::None;
        ErrorCode otherType = ErrorCode::None;
    };

    void Access(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                TestCall call) noexcept {
        const bool visits = call == TestCall::EnterState || call == TestCall::TestCondition;
        const PropertyRefData* refs = context.InstanceDataAs<PropertyRefData>(node);
        if (!visits || refs == nullptr || count == MaxVisits) {
            return;
        }

        Visit& visit = items[count];
        ++count;
        visit.bound = refs->count.IsBound();
        visit.address = refs->count.GetMutablePtr<int32>(context) != nullptr;
        float real = 0.0f;
        visit.otherType = CodeOf(refs->count.TryRead(context, real));
        visit.read = CodeOf(refs->count.TryRead(context, visit.value));
        visit.write =
            CodeOf(refs->count.TryWrite(context, WrittenValue + static_cast<int32>(count)));
    }

    static ErrorCode CodeOf(const Result<void>& result) noexcept {
        return result ? ErrorCode::None : result.Error();
    }

    // index번째에 value를 읽고 썼는지다.
    bool Read(uint32 index, int32 value) const noexcept {
        const Visit& visit = items[index];
        return index < count && visit.bound && visit.read == ErrorCode::None &&
               visit.write == ErrorCode::None && visit.otherType == ErrorCode::TypeMismatch &&
               visit.value == value;
    }

    // index번째의 읽기·쓰기가 모두 code로 실패했는지다. 다른 형식의 읽기는 other로 실패한다.
    bool Fails(uint32 index, ErrorCode code, ErrorCode other) const noexcept {
        const Visit& visit = items[index];
        return index < count && visit.bound && !visit.address && visit.read == code &&
               visit.write == code && visit.otherType == other;
    }

    Visit items[MaxVisits];
    uint32 count = 0;
};

int32 SourceResult(ExecRun& run, const ReferenceTree& tree) noexcept {
    const PropertyRefSourceData* data = InstanceOf<PropertyRefSourceData>(run, tree.sourceTask);
    return data != nullptr ? data->result : -1;
}

} // namespace

// 같은 Subtree의 노드가 부른 상태마다 다른 자리를 읽고 쓴다. 노드 출력이면 주소도 준다.
TEST(StateTreeParameterRef_TwoCallers) {
    Visits visits;
    CallbackOf access([&visits](StateTreeExecutionContext& context,
                                const StateTreeRuntimeNode& node,
                                TestCall call) noexcept { visits.Access(context, node, call); });
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle other = tree.Linked(tree.root, "Other", tree.sub);
    const Guid second = AddParametersId(tree, other);
    const Guid node = AddRefTask(tree, tree.x, "Writer", tree.target, &access);
    REQUIRE(second != Guid{} && node != Guid{});
    REQUIRE(tree.Point(tree.sourceTask, tree.SourceField("result"), tree.own));
    REQUIRE(tree.Point(tree.globals, BagValue(), second));
    REQUIRE(tree.Follow(tree.inner, node));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, other).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(visits.count == 1 && visits.Read(0, SourceValue) && visits.items[0].address);
    CHECK(SourceResult(run, tree) == WrittenValue + 1);
    CHECK(ValueOf(run.data.GlobalParameters()) == GlobalValue);
    CHECK(run.Ticks("Root.Other.Sub.X"));
    CHECK(visits.count == 2 && visits.Read(1, GlobalValue) && !visits.items[1].address);
    CHECK(SourceResult(run, tree) == WrittenValue + 1);
    CHECK(ValueOf(run.data.GlobalParameters()) == WrittenValue + 2);
    CHECK(run.Stops());
}

// ref를 ref로 넘기면 세 frame과 일반 상태의 매개변수를 거쳐도 처음 자리에 닿는다.
TEST(StateTreeParameterRef_Nested) {
    Visits visits;
    CallbackOf access([&visits](StateTreeExecutionContext& context,
                                const StateTreeRuntimeNode& node,
                                TestCall call) noexcept { visits.Access(context, node, call); });
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const StateTreeParameterRef reference = StateTreeParameterRef::To<int32>();
    const ObjectHandle deep = tree.Subtree(ObjectHandle{}, "Deep");
    const ObjectHandle leaf = tree.Child(deep, "Leaf");
    const ObjectHandle toDeep = tree.Linked(tree.sub, "ToDeep", deep);
    const Guid deepReference = AddReference(tree, deep, reference);
    const Guid leafReference = AddReference(tree, leaf, reference);
    const Guid nested = AddParametersId(tree, toDeep);
    const Guid node = AddRefTask(tree, leaf, "Writer", tree.target, &access);
    REQUIRE(deepReference != Guid{} && leafReference != Guid{} && nested != Guid{});
    REQUIRE(node != Guid{});
    REQUIRE(tree.Point(tree.globals, BagValue(), tree.own));
    REQUIRE(tree.Point(tree.inner, BagValue(), nested));
    REQUIRE(tree.Point(deepReference, BagValue(), leafReference));
    REQUIRE(tree.Follow(leafReference, node));
    REQUIRE(!tree.Goto(tree.x, Trigger::OnTick, toDeep).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(run.Ticks("Root.Call.Sub.ToDeep.Deep.Leaf"));
    CHECK(visits.count == 1 && visits.Read(0, GlobalValue));
    CHECK(ValueOf(run.data.GlobalParameters()) == WrittenValue + 1);
    CHECK(run.Stops());
}

// 고르는 동안의 condition은 고르는 중인 연결 상태의 ref를 따라간다. 가리킨 task가 아직 없으면
// NotFound이고, 들어간 뒤에는 닿는다.
TEST(StateTreeParameterRef_Selection) {
    for (const bool global : {false, true}) {
        Visits tested;
        Visits entered;
        CallbackOf onCondition(
            [&tested](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                      TestCall call) noexcept { tested.Access(context, node, call); });
        CallbackOf onTask(
            [&entered](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                       TestCall call) noexcept { entered.Access(context, node, call); });
        ReferenceTree tree;
        REQUIRE(tree.ready);
        const Guid condition = AddRefCondition(tree, tree.x, "Test", tree.target, &onCondition);
        const Guid task = AddRefTask(tree, tree.x, "Writer", tree.target, &onTask);
        REQUIRE(condition != Guid{} && task != Guid{});
        REQUIRE(global ? tree.Point(tree.globals, BagValue(), tree.own)
                       : tree.Point(tree.sourceTask, tree.SourceField("result"), tree.own));
        REQUIRE(tree.Follow(tree.inner, condition) && tree.Follow(tree.inner, task));
        DelegateRun run(tree);
        REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
        CHECK(tested.count == 1 && entered.count == 1);
        // 형식은 자리를 찾기 전에 본다.
        CHECK(global ? tested.Read(0, GlobalValue)
                     : tested.Fails(0, ErrorCode::NotFound, ErrorCode::TypeMismatch));
        CHECK(entered.Read(0, global ? WrittenValue + 1 : SourceValue));
        CHECK(run.Stops());
    }
}

// 묶이지 않은 매개변수 ref를 따라가면 NotReady다: 선택 ref를 묶지 않은 연결 상태, 연결 없이 들어간
// Subtree. 노드의 ref는 묶여 있다.
TEST(StateTreeParameterRef_Unbound) {
    for (const bool bound : {false, true}) {
        Visits visits;
        CallbackOf access(
            [&visits](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                      TestCall call) noexcept { visits.Access(context, node, call); });
        // 에셋 기본값에 실행 중 값을 대입했으면 옛 번호가 들어 있다. 컴파일이 비운다.
        StateTreeParameterRef stale = StateTreeParameterRef::ToOptional<int32>();
        stale.index = StateTreeIndex16{0};
        ReferenceTree tree(stale);
        REQUIRE(tree.ready);
        const Guid node = AddRefTask(tree, tree.x, "Writer", tree.target, &access);
        REQUIRE(node != Guid{} && tree.Follow(tree.inner, node));
        REQUIRE(!bound || tree.Point(tree.globals, BagValue(), tree.own));
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(bound ? visits.Read(0, GlobalValue)
                    : visits.Fails(0, ErrorCode::NotReady, ErrorCode::NotReady));
        run.context.RequestTransition(
            state_tree_exec_test::StateNamed(*run.data.Template(), "Sub"));
        CHECK(run.Ticks("Sub.X"));
        CHECK(visits.count == 2 && visits.Fails(1, ErrorCode::NotReady, ErrorCode::NotReady));
        CHECK(ValueOf(run.data.GlobalParameters()) == (bound ? WrittenValue + 1 : GlobalValue));
        CHECK(run.Stops());
    }
}

// 매개변수 ref가 event를 가리키면 읽기만 한다(SRD63).
TEST(StateTreeParameterRef_Event) {
    Visits visits;
    CallbackOf access([&visits](StateTreeExecutionContext& context,
                                const StateTreeRuntimeNode& node,
                                TestCall call) noexcept { visits.Access(context, node, call); });
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle linked = tree.Linked(tree.b, "OnEvent", tree.sub);
    const Guid parameters = AddParametersId(tree, linked);
    const Guid node = AddRefTask(tree, tree.x, "Writer", tree.target, &access);
    REQUIRE(parameters != Guid{} && node != Guid{});
    REQUIRE(
        RequireEvent(tree, tree.b, EventDesc(tree.mode, GeneratedType<TestContextValue>::Id())));
    REQUIRE(tree.Point(tree.globals, BagValue(), tree.own));
    REQUIRE(FeedEvent(tree, StateId(tree, tree.b), parameters, BagValue()));
    REQUIRE(tree.Follow(tree.inner, node));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    REQUIRE(Send(tree, run.context, tree.mode, EventValue));
    CHECK(run.Ticks("Root.B.OnEvent.Sub.X"));
    REQUIRE(visits.count == 2);
    const Visits::Visit& visit = visits.items[1];
    CHECK(visit.read == ErrorCode::None && visit.value == EventValue);
    CHECK(visit.write == ErrorCode::Unsupported && !visit.address);
    CHECK(run.Stops());
}

// ref를 담은 struct의 안쪽 ref도 이어 간다. 그 struct를 통째로 복사해 ref가 자기를 가리키게 되면
// 멈추고 NotReady다.
TEST(StateTreeParameterRef_StructAndCycle) {
    // 받은 struct를 그대로 내보낸다.
    CallbackOf pass([](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                       TestCall call) noexcept {
        ParameterRefCopyData* data = context.InstanceDataAs<ParameterRefCopyData>(node);
        if (call == TestCall::EnterState && data != nullptr) {
            data->output = data->input;
        }
    });
    Visits visits;
    CallbackOf access([&visits](StateTreeExecutionContext& context,
                                const StateTreeRuntimeNode& node,
                                TestCall call) noexcept { visits.Access(context, node, call); });
    ReferenceTree tree;
    REQUIRE(tree.ready);
    const ParameterRefNodeData holder;
    const ParameterRefCopyData copy;
    const Guid outer = AddHolder(tree, tree.root, holder);
    const Guid nested = AddHolder(tree, tree.b, holder);
    const Guid before = AddRefTask(tree, tree.b, "Before", tree.target, &access);
    const Guid copier = AddRefTask(tree, tree.b, "Copy", copy, &pass);
    const Guid after = AddRefTask(tree, tree.b, "After", tree.target, &access);
    REQUIRE(outer != Guid{} && nested != Guid{});
    REQUIRE(before != Guid{} && copier != Guid{} && after != Guid{});
    const StateTreeBindingSegment bag[] = {BagValue()};
    const StateTreeBindingSegment held[] = {BagValue(), HeldReference(tree)};
    const StateTreeBindingSegment count[] = {FieldSegment<PropertyRefData>(tree, "count")};
    const StateTreeBindingSegment input[] = {FieldSegment<ParameterRefCopyData>(tree, "input")};
    const StateTreeBindingSegment output[] = {FieldSegment<ParameterRefCopyData>(tree, "output")};
    REQUIRE(tree.Point(tree.globals, BagValue(), tree.own));
    REQUIRE(BindPath(tree, tree.globals, Segments(bag), outer, Segments(held)));
    REQUIRE(BindPath(tree, outer, Segments(held), nested, Segments(held)));
    REQUIRE(BindPath(tree, outer, Segments(held), before, Segments(count)));
    REQUIRE(BindPath(tree, outer, Segments(held), after, Segments(count)));
    REQUIRE(BindPath(tree, nested, Segments(bag), copier, Segments(input)));
    REQUIRE(BindPath(tree, outer, Segments(bag), copier, Segments(output)));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    CHECK(run.Ticks("Root.B"));
    CHECK(visits.count == 2 && visits.Read(0, GlobalValue));
    CHECK(visits.Fails(1, ErrorCode::NotReady, ErrorCode::NotReady));
    CHECK(logs.Count(LogLevel::Error, CycleTemplate) > 0);
    CHECK(run.Stops());
}

// struct와 글을 가리키는 ref도 frame을 건너 같은 자리에 닿는다.
TEST(StateTreeParameterRef_StructAndText) {
    ReferenceTree tree(StateTreeParameterRef::To<TestContextValue>());
    REQUIRE(tree.ready);
    tree.source.inner.value = SourceValue;
    const BagMember members[] = {{"Value", PropertyBagPropertyType::String}};
    StateTree* const asset = tree.Get<StateTree>(tree.tree);
    REQUIRE(
        MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, asset->parameters));
    REQUIRE(asset->parameters.SetString(ValueName, GlobalText));
    const ObjectHandle textSub = tree.Subtree(ObjectHandle{}, "TextSub");
    const ObjectHandle textCall = tree.Linked(tree.root, "TextCall", textSub);
    const Guid textInner = AddReference(tree, textSub, StateTreeParameterRef::To<String>());
    const Guid textOwn = AddParametersId(tree, textCall);
    uint32 structs = 0;
    uint32 texts = 0;
    Allocator* const allocator = &tree.scene.env.allocator;
    CallbackOf access([&structs, &texts, allocator](StateTreeExecutionContext& context,
                                                    const StateTreeRuntimeNode& node,
                                                    TestCall call) noexcept {
        const PropertyRefData* refs = context.InstanceDataAs<PropertyRefData>(node);
        if (call != TestCall::EnterState || refs == nullptr) {
            return;
        }

        TestContextValue value;
        if (refs->inner.TryRead(context, value) && value.value == SourceValue) {
            value.value = WrittenValue;
            const TestContextValue* stored = refs->inner.GetMutablePtr<TestContextValue>(context);
            structs += refs->inner.TryWrite(context, value) && stored != nullptr &&
                       stored->value == WrittenValue;
        }

        String text(*allocator);
        if (refs->text.TryRead(context, text) && text.View() == GlobalText &&
            text.TryAssign(WrittenText)) {
            texts += refs->text.TryWrite(context, text).IsOk();
        }
    });
    const Guid structNode = AddRefTask(tree, tree.x, "Struct", tree.target, &access);
    const Guid textNode = AddRefTask(tree, textSub, "Text", tree.target, &access);
    REQUIRE(textInner != Guid{} && textOwn != Guid{});
    REQUIRE(structNode != Guid{} && textNode != Guid{});
    REQUIRE(tree.Point(tree.sourceTask, tree.SourceField("inner"), tree.own));
    REQUIRE(tree.Point(tree.globals, BagValue(), textOwn));
    REQUIRE(tree.Follow(tree.inner, structNode, "inner"));
    REQUIRE(tree.Follow(textInner, textNode, "text"));
    REQUIRE(!tree.Goto(tree.call, Trigger::OnTick, textCall).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started && run.ActiveIs("Root.Call.Sub.X"));
    CHECK(structs == 1 && texts == 0);
    CHECK(InstanceOf<PropertyRefSourceData>(run, tree.sourceTask)->inner.value == WrittenValue);
    CHECK(run.Ticks("Root.TextCall.TextSub"));
    CHECK(structs == 1 && texts == 1);
    CHECK(run.data.GlobalParameters().GetString(ValueName).Value() == WrittenText);
    CHECK(run.Stops());
}

} // namespace state_tree_parameter_ref_tests_file

} // namespace rocks::test
