#include "StateTreeCompileMessages.h"
#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeCompletionDispatcher.h>

// delegate 컴파일 시험이다(Docs/Design/StateTree 9.12절, SR3c): 이을 수 있는 자리, 번호, task 끝남
// 표, OnDelegate 전환, 진단.
namespace rocks::test {

namespace state_tree_delegate_compile_tests_file {

namespace {

using namespace state_tree_delegate_test;
using namespace state_tree_test;
using Completion = StateTreeTaskCompletionCondition;
using Trigger = StateTreeTransitionTrigger;

constexpr StateTreeIndex16 StaleIndex{5};

// 시험이 쓰는 case 하나가 다르면 번호와 함께 실패로 남긴다.
void CheckCase(usize index, bool passed) noexcept {
    if (passed) {
        return;
    }

    char message[64];
    FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
    text.AppendFormat("delegate case {}", index);
    message[text.View().ByteCount()] = 0;
    RecordFailure(message, __FILE__, __LINE__);
}

// 뿌리 Root[매개변수·condition RC·task RT·RT2] 아래 A[condition AC·task AT]와 B[task BT]다. 전역
// task GT가 있다. 노드의 instance는 모두 DelegateData다.
struct CompileTree : DelegateScene {
    CompileTree() noexcept {
        if (!values.links.TryPushBack(DelegateLinkData{}) ||
            !values.links.TryPushBack(DelegateLinkData{})) {
            return;
        }

        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        parameters = AddParameters(*this, root, 1);
        globalTask = Add(ObjectHandle{}, "GT");
        rootCondition = AddRefCondition(*this, root, "RC", values);
        rootTask = Add(root, "RT");
        secondTask = Add(root, "RT2");
        aCondition = AddRefCondition(*this, a, "AC", values);
        aTask = Add(a, "AT");
        bTask = Add(b, "BT");
        for (const Guid& id : {parameters, globalTask, rootCondition, rootTask, secondTask,
                               aCondition, aTask, bTask}) {
            if (id == Guid{}) {
                return;
            }
        }

        ready = Ready();
    }

    // 빌드가 실패하고 error를 한 번 냈는지다.
    bool Fails(const char* error) noexcept {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        return Build().Get() == nullptr && logs.Count(LogLevel::Error, error) == 1;
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    Guid parameters;
    Guid globalTask;
    Guid rootCondition;
    Guid rootTask;
    Guid secondTask;
    Guid aCondition;
    Guid aTask;
    Guid bTask;
    bool ready = false;
};

} // namespace

// 같은 자리의 dispatcher는 번호 하나를 나누고, 번호는 대상 노드 순·에셋 순, 그 뒤 전환 순이다.
// listener는 자리마다 번호가 다르다. 같은 에셋을 두 번 빌드하면 같다.
TEST(StateTreeCompile_DelegateNumbers) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.OnDelegate(tree.a, tree.b);
    REQUIRE(tree.Hear(transition, tree.aTask, "first"));
    REQUIRE(tree.Listen(tree.rootTask, "second", tree.bTask));
    REQUIRE(tree.Listen(tree.rootTask, "second", tree.aTask, "other"));
    REQUIRE(tree.Listen(tree.rootTask, "first", tree.aTask));
    const SharedPtr<const StateTreeTemplate> first = tree.Build();
    const SharedPtr<const StateTreeTemplate> second = tree.Build();
    REQUIRE(first.Get() != nullptr && second.Get() != nullptr);
    for (const StateTreeTemplate* templ : {first.Get(), second.Get()}) {
        const DelegateData& from = DefaultsOf<DelegateData>(*templ, tree.rootTask);
        const DelegateData& a = DefaultsOf<DelegateData>(*templ, tree.aTask);
        const DelegateData& b = DefaultsOf<DelegateData>(*templ, tree.bTask);
        CHECK(from.second.index.value == 0 && from.first.index.value == 1);
        CHECK(a.first.index.value == 2 && !a.second.index.IsValid());
        CHECK(a.other.dispatcher == from.second.index && a.other.index.value == 0);
        CHECK(a.listener.dispatcher == from.first.index && a.listener.index.value == 1);
        CHECK(b.listener.dispatcher == from.second.index && b.listener.index.value == 2);
        CHECK(!b.other.IsBound() && !from.listener.IsBound());
        REQUIRE(templ->Transitions().Size() == 1);
        CHECK(templ->Transitions()[0].requiredDelegate == a.first.index);
        CHECK(templ->DelegateTransitionCount() == 1);
        CHECK(templ->Copies().IsEmpty() && templ->CompletionDispatchers().IsEmpty());
        const StateTreeStateHandle state = state_tree_exec_test::StateNamed(*templ, "A");
        CHECK(templ->States()[state.index].hasDelegateTriggerTransitions);
        CHECK(!templ->States()[0].hasDelegateTriggerTransitions);
    }

    // 에셋 값은 그대로다(컴파일은 template 기본값에만 쓴다).
    CHECK(!tree.values.first.IsBound() && !tree.values.listener.IsBound());
}

// 듣는 쪽은 앞서 갱신되는 evaluator·task의 dispatcher 멤버만 듣는다.
TEST(StateTreeCompile_DelegateSources) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment first[] = {tree.Field("first")};
    const StateTreeBindingSegment inner[] = {tree.Field("link"), tree.LinkField("dispatcher")};
    const StateTreeBindingSegment item[] = {tree.Field("links", 1), tree.LinkField("dispatcher")};
    const StateTreeBindingSegment missing[] = {tree.Field("links", 2),
                                               tree.LinkField("dispatcher")};
    const StateTreeBindingSegment listener[] = {tree.Field("listener")};
    const StateTreeBindingSegment count[] = {tree.Field("count")};
    const StateTreeBindingSegment bag[] = {BagValue()};
    struct Case {
        Guid source;
        Segments path;
        // 기대 진단이다(null이면 빌드가 성공한다).
        const char* error;
    };

    const Case cases[] = {{tree.globalTask, first, nullptr},
                          {tree.rootTask, first, nullptr},
                          {tree.rootTask, inner, nullptr},
                          {tree.rootTask, item, nullptr},
                          {tree.rootTask, missing, DelegateNotInDefaultTemplate},
                          {tree.rootTask, listener, DelegateSourceTemplate},
                          {tree.rootTask, count, DelegateSourceTemplate},
                          {tree.rootTask, {}, DelegateSourceTemplate},
                          {tree.parameters, bag, DelegateSourceTemplate},
                          {tree.rootCondition, first, DelegateSourceTemplate},
                          {tree.bTask, first, SourceNotUpdatedTemplate},
                          {tree.aTask, first, SourceNotUpdatedTemplate},
                          {tree.scene.NextId(), first, SourceNotFoundTemplate}};
    const StateTreeBindingSegment to[] = {tree.Field("listener")};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& entry = cases[index];
        tree.ClearBindings();
        REQUIRE(BindPath(tree, entry.source, entry.path, tree.aTask, Segments(to)));
        if (entry.error != nullptr) {
            CheckCase(index, tree.Fails(entry.error));
            continue;
        }

        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        CheckCase(index, templ.Get() != nullptr &&
                             DefaultsOf<DelegateData>(*templ, tree.aTask).listener.IsBound());
    }
}

// listener는 evaluator·task의 것만 이을 수 있다. 안쪽 struct와 배열 원소의 것도 된다.
TEST(StateTreeCompile_DelegateTargets) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const StateTreeBindingSegment first[] = {tree.Field("first")};
    const StateTreeBindingSegment inner[] = {tree.Field("link"), tree.LinkField("listener")};
    const StateTreeBindingSegment item[] = {tree.Field("links", 1), tree.LinkField("listener")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), tree.aTask, Segments(inner)));
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), tree.aTask, Segments(item)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const DelegateData& a = DefaultsOf<DelegateData>(*templ, tree.aTask);
    CHECK(a.link.listener.IsBound() && a.links[1].listener.IsBound());
    CHECK(!a.links[0].listener.IsBound() && !a.listener.IsBound());

    const StateTreeBindingSegment missing[] = {tree.Field("links", 2), tree.LinkField("listener")};
    tree.ClearBindings();
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), tree.aTask, Segments(missing)));
    CHECK(tree.Fails(DelegateNotInDefaultTemplate));
    tree.ClearBindings();
    REQUIRE(tree.Listen(tree.rootTask, "first", tree.aCondition));
    CHECK(tree.Fails(DelegateListenerPlaceTemplate));
    tree.ClearBindings();
    REQUIRE(tree.Listen(tree.rootTask, "first", tree.aTask) &&
            tree.Listen(tree.rootTask, "second", tree.aTask));
    CHECK(tree.Fails(BoundTwiceTemplate));

    // 상태 매개변수의 listener다.
    const BagMember members[] = {{"Listener", PropertyBagPropertyType::Struct,
                                  GeneratedType<StateTreeDelegateListener>::Id()}};
    StateTreeState* state = tree.Get<StateTreeState>(tree.a);
    REQUIRE(
        MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members, state->parameters));
    state->parametersId = tree.scene.NextId();
    tree.ClearBindings();
    const StateTreeBindingSegment bag[] = {BagValue()};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), state->parametersId, Segments(bag)));
    CHECK(tree.Fails(DelegateListenerPlaceTemplate));
}

// dispatcher와 listener의 값은 복사하거나 property ref로 가리킬 수 없다.
TEST(StateTreeCompile_DelegateCopies) {
    CompileTree tree;
    REQUIRE(tree.ready);
    struct Case {
        StringView source;
        StringView target;
    };

    const Case cases[] = {
        {"first", "count"}, {"listener", "count"}, {"first", "first"}, {"count", "first"}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        tree.ClearBindings();
        REQUIRE(tree.Listen(tree.rootTask, cases[index].source, tree.aTask, cases[index].target));
        CheckCase(index, tree.Fails(DelegateCopyTemplate));
    }

    // delegate를 담은 struct와 그 배열도 통째로는 복사하지 않는다. 다른 멤버는 복사한다.
    const Case holders[] = {{"link", "link"}, {"links", "links"}};
    for (usize index = 0; index < sizeof(holders) / sizeof(holders[0]); ++index) {
        tree.ClearBindings();
        REQUIRE(
            tree.Listen(tree.rootTask, holders[index].source, tree.aTask, holders[index].target));
        CheckCase(index, tree.Fails(DelegateCopyTemplate));
    }

    tree.ClearBindings();
    REQUIRE(tree.Listen(tree.rootTask, "count", tree.aTask, "count"));
    CHECK(tree.Build().Get() != nullptr);

    const PropertyRefData references;
    const Guid reader = AddRefTask(tree, tree.a, "RefT", references);
    REQUIRE(reader != Guid{});
    tree.ClearBindings();
    const StateTreeBindingSegment first[] = {tree.Field("first")};
    const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(tree, "count")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), reader, Segments(to)));
    CHECK(tree.Fails(DelegateCopyTemplate));
}

// listener의 용도 플래그는 BindInput만 된다. BindInput이면 반드시 이어야 한다.
TEST(StateTreeCompile_DelegateUsage) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const DelegateUsageData usage;
    const DelegateBadData bad;
    const Guid required = AddRefTask(tree, tree.a, "Required", usage);
    REQUIRE(required != Guid{});
    CHECK(tree.Fails("State Tree ({Asset}): input property '{Property}' on {Node} is expected to "
                     "have a binding"));
    const StateTreeBindingSegment first[] = {tree.Field("first")};
    const StateTreeBindingSegment input[] = {FieldSegment<DelegateUsageData>(tree, "required")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), required, Segments(input)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(DefaultsOf<DelegateUsageData>(*templ, required).required.IsBound());

    const Guid output = AddRefTask(tree, tree.a, "Output", bad);
    REQUIRE(output != Guid{});
    CHECK(tree.Fails(DelegateUsageTemplate));
    const StateTreeBindingSegment wrong[] = {FieldSegment<DelegateBadData>(tree, "output")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(first), output, Segments(wrong)));
    CHECK(tree.Fails(DelegateUsageTemplate));
}

// 에셋 기본값에 남은 옛 번호는 지운다.
TEST(StateTreeCompile_DelegateStale) {
    CompileTree tree;
    REQUIRE(tree.ready);
    tree.values.first.index = StaleIndex;
    tree.values.second.index = StateTreeIndex16{0};
    tree.values.link.dispatcher.index = StateTreeIndex16{0};
    tree.values.link.listener.dispatcher = StateTreeIndex16{0};
    tree.values.link.listener.index = StateTreeIndex16{0};
    for (state_tree_fixture::DelegateLinkData& link : tree.values.links) {
        link.dispatcher.index = StateTreeIndex16{0};
        link.listener.dispatcher = StateTreeIndex16{0};
    }

    tree.values.listener.dispatcher = StaleIndex;
    tree.values.listener.index = StaleIndex;
    REQUIRE(tree.Listen(tree.rootTask, "second", tree.aTask, "other"));
    const StateTreeBindingSegment inner[] = {tree.Field("link"), tree.LinkField("dispatcher")};
    const StateTreeBindingSegment to[] = {tree.Field("listener")};
    REQUIRE(BindPath(tree, tree.rootTask, Segments(inner), tree.bTask, Segments(to)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const DelegateData& from = DefaultsOf<DelegateData>(*templ, tree.rootTask);
    CHECK(!from.first.IsBound() && !from.listener.IsBound());
    CHECK(from.second.index.value == 0 && from.link.dispatcher.index.value == 1);
    CHECK(!DefaultsOf<DelegateData>(*templ, tree.aTask).listener.IsBound());
    CHECK(DefaultsOf<DelegateData>(*templ, tree.bTask).listener.dispatcher.value == 1);
    // 안쪽 struct와 배열 원소의 것도 비운다. 남으면 다른 자리의 번호와 겹친다.
    for (const Guid& id : {tree.rootTask, tree.aTask, tree.bTask}) {
        const DelegateData& data = DefaultsOf<DelegateData>(*templ, id);
        CHECK(id == tree.rootTask || !data.link.dispatcher.IsBound());
        CHECK(!data.link.listener.IsBound() && !data.link.listener.index.IsValid());
        REQUIRE(data.links.Size() == 2);
        for (const state_tree_fixture::DelegateLinkData& link : data.links) {
            CHECK(!link.dispatcher.IsBound() && !link.listener.IsBound());
        }
    }
}

// task의 끝남은 (task, 종류)마다 번호 하나다. 그 task에만 마커를 단다. instance가 없는 task도 된다.
TEST(StateTreeCompile_DelegateCompletion) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle plainNode =
        tree.scene.Node<state_tree_fixture::TestTaskNoInstance>(tree.tree, "Plain");
    REQUIRE(tree.scene.AddTask(tree.root, plainNode));
    const Guid plain = IdOf<state_tree_fixture::TestTaskNoInstance>(tree, plainNode);
    REQUIRE(tree.ListenCompletion(tree.rootTask, Completion::Fails, tree.aTask));
    REQUIRE(tree.ListenCompletion(plain, Completion::Fails, tree.aTask, "other"));
    REQUIRE(tree.ListenCompletion(tree.rootTask, Completion::Fails, tree.bTask));
    REQUIRE(tree.ListenCompletion(tree.rootTask, Completion::Succeeds, tree.bTask, "other"));
    REQUIRE(
        tree.HearCompletion(tree.OnDelegate(tree.root, tree.b), tree.aTask, Completion::Completes));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    const Span<const StateTreeCompletionDispatcher> entries = templ->CompletionDispatchers();
    REQUIRE(entries.Size() == 4);
    struct Expected {
        Guid node;
        Completion condition;
    };

    const Expected expected[] = {{tree.rootTask, Completion::Fails},
                                 {plain, Completion::Fails},
                                 {tree.rootTask, Completion::Succeeds},
                                 {tree.aTask, Completion::Completes}};
    for (usize index = 0; index < entries.Size(); ++index) {
        CheckCase(index, entries[index].node == templ->FindNode(expected[index].node) &&
                             entries[index].condition == expected[index].condition &&
                             entries[index].dispatcher.value == index);
    }

    const auto marked = [&](const Guid& id) noexcept {
        return static_cast<const StateTreeRuntimeTask&>(state_tree_binding_test::NodeOf(*templ, id))
            .HasCompletionDispatcher();
    };
    CHECK(marked(tree.rootTask) && marked(plain) && marked(tree.aTask));
    CHECK(!marked(tree.secondTask) && !marked(tree.bTask));
    CHECK(DefaultsOf<DelegateData>(*templ, tree.aTask).listener.dispatcher ==
          DefaultsOf<DelegateData>(*templ, tree.bTask).listener.dispatcher);
    CHECK(templ->Transitions()[0].requiredDelegate.value == 3);
}

// 끝남 binding은 소스가 task이고 소스 경로가 비고 대상이 listener여야 한다.
TEST(StateTreeCompile_DelegateCompletionErrors) {
    CompileTree tree;
    REQUIRE(tree.ready);
    for (const Guid& source : {tree.rootCondition, tree.parameters, tree.scene.NextId()}) {
        tree.ClearBindings();
        REQUIRE(tree.ListenCompletion(source, Completion::Completes, tree.aTask));
        CHECK(tree.Fails(DelegateCompletionTemplate));
    }

    tree.ClearBindings();
    REQUIRE(tree.Listen(tree.rootTask, "first", tree.aTask) &&
            tree.SetCompletion(Completion::Succeeds));
    CHECK(tree.Fails(DelegateCompletionTemplate));
    tree.ClearBindings();
    REQUIRE(tree.ListenCompletion(tree.rootTask, Completion::Succeeds, tree.aTask, "count"));
    CHECK(tree.Fails(DelegateCompletionTemplate));
    tree.ClearBindings();
    REQUIRE(tree.ListenCompletion(tree.bTask, Completion::Succeeds, tree.aTask));
    CHECK(tree.Fails(SourceNotUpdatedTemplate));
}

// OnDelegate 전환은 delegateListener가 이어져야 한다(꺼진 전환도). 접근 규칙은 보지 않는다.
TEST(StateTreeCompile_DelegateTransition) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.OnDelegate(tree.root, tree.b);
    REQUIRE(!transition.IsNull());
    CHECK(tree.Fails(DelegateTransitionTemplate));
    tree.Get<StateTreeTransition>(transition)->transitionEnabled = false;
    CHECK(tree.Fails(DelegateTransitionTemplate));

    // 꺼진 전환은 마커와 상한에 들지 않는다. 부모의 전환이 자식의 task를 듣는다.
    REQUIRE(tree.Hear(transition, tree.aTask, "first"));
    SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->DelegateTransitionCount() == 0);
    CHECK(!templ->States()[0].hasDelegateTriggerTransitions);
    CHECK(templ->Transitions()[0].requiredDelegate.IsValid());
    tree.Get<StateTreeTransition>(transition)->transitionEnabled = true;
    templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->DelegateTransitionCount() == 1);
    CHECK(templ->States()[0].hasDelegateTriggerTransitions);

    REQUIRE(tree.Hear(transition, tree.rootTask, "first"));
    CHECK(tree.Fails(BoundTwiceTemplate));
    tree.ClearBindings();
    REQUIRE(tree.Hear(transition, tree.rootTask, "count"));
    CHECK(tree.Fails(DelegateSourceTemplate));

    // 다른 멤버나 빈 경로는 이을 수 없고, 그 오류만 난다.
    const Guid id = TransitionId(tree, transition);
    const StateTreeBindingSegment first[] = {tree.Field("first")};
    const StateTreeBindingSegment wrong[] = {tree.Field("count")};
    for (const Segments path : {Segments(), Segments(wrong)}) {
        tree.ClearBindings();
        REQUIRE(BindPath(tree, tree.rootTask, Segments(first), id, path));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, DelegateTransitionPathTemplate) == 1);
        CHECK(logs.Count(LogLevel::Error, DelegateTransitionTemplate) == 0);
    }
}

// trigger가 OnDelegate가 아닌 전환의 listener binding은 쓰지 않는다(소스가 없어도 된다).
TEST(StateTreeCompile_DelegateOtherTrigger) {
    CompileTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.Goto(tree.a, Trigger::OnTick, tree.b);
    REQUIRE(tree.Hear(transition, tree.scene.NextId(), "first"));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!templ->Transitions()[0].requiredDelegate.IsValid());
    CHECK(templ->DelegateTransitionCount() == 0);
}

} // namespace state_tree_delegate_compile_tests_file

} // namespace rocks::test
