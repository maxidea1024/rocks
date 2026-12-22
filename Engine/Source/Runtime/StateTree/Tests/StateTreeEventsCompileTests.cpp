#include "StateTreeCompileMessages.h"
#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/StateTreeCompactState.h>
#include <StateTree/StateTreeCompactTransition.h>
#include <StateTree/StateTreePropertyCopy.h>
#include <StateTree/StateTreeTemplate.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.generated.h>
#include <StateTree/Tasks/StateTreeRunParallelStateTreeTaskInstanceData.h>

// event 컴파일 시험이다(Docs/Design/StateTree 9.3·9.4·9.9절, SR3a): 서술 검사와 압축 값, 전환과
// 대상 상태의 서술 맞춤, trigger와 실행 마커, event 소스 접근 규칙, payload 형식 보장, 읽기 전용,
// id.
namespace rocks::test {

namespace state_tree_events_compile_tests_file {

namespace {

using namespace state_tree_event_test;
using namespace state_tree_test;
using state_tree_exec_test::StateNamed;
using state_tree_fixture::ProbeEvaluator;
using Source = StateTreeDataSourceType;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

constexpr Guid TagA{0x5352336100000000ull, 1};
constexpr Guid TagB{0x5352336100000000ull, 2};
constexpr Guid UnknownType{0x5352336100000000ull, 99};
constexpr int32 StateValue = 2;

// passed가 거짓이면 case 번호를 시험 실패로 남긴다.
void CheckCase(usize index, bool passed) noexcept {
    if (passed) {
        return;
    }

    char message[64];
    FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
    text.AppendFormat("event compile case {}", index);
    message[text.View().ByteCount()] = 0;
    RecordFailure(message, __FILE__, __LINE__);
}

// Root{A, B}이고 A에서 B로 가는 OnEvent 전환이 있다.
struct EventTree {
    explicit EventTree(const StateTreeEventDesc& desc) noexcept : exec(1) {
        root = exec.Root("Root");
        a = exec.Child(root, "A");
        b = exec.Child(root, "B");
        transition = OnEvent(exec, a, b, desc);
        ready = exec.scene.registered && !b.IsNull() && !transition.IsNull();
    }

    // 빌드가 message 하나를 남기고 code로 실패하는지다.
    bool FailsWith(const char* message, ErrorCode code) noexcept {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        auto built = exec.scene.Build(exec.tree);
        return !built && built.Error() == code && logs.Count(LogLevel::Error, message) == 1 &&
               logs.capture.count == 1;
    }

    ExecScene exec;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle transition;
    bool ready = false;
};

} // namespace

// 서술은 태그나 payload 형식이 있어야 하고 형식은 등록된 struct여야 한다. 맞으면 압축 값에 그대로
// 있다.
TEST(StateTreeEvents_CompileDescs) {
    const Guid base = GeneratedType<TestContextValue>::Id();
    {
        EventTree tree(EventDesc(Guid{}));
        REQUIRE(tree.ready);
        CHECK(tree.FailsWith(TransitionEventNotSetTemplate, ErrorCode::InvalidArgument));
    }

    {
        EventTree tree(EventDesc(TagA));
        REQUIRE(tree.ready);
        REQUIRE(RequireEvent(tree.exec, tree.root, EventDesc(Guid{})));
        CHECK(tree.FailsWith(EventNotSetTemplate, ErrorCode::InvalidArgument));
    }

    // 등록되지 않은 형식과 struct가 아닌 형식이다.
    struct BadType {
        Guid type;
        ErrorCode code;
    };

    for (const BadType& bad :
         {BadType{UnknownType, ErrorCode::NotFound},
          BadType{GeneratedType<TestContextEnum>::Id(), ErrorCode::TypeMismatch}}) {
        EventTree onTransition(EventDesc(TagA, bad.type));
        REQUIRE(onTransition.ready);
        CHECK(onTransition.FailsWith(EventPayloadTypeTemplate, bad.code));
        EventTree onState(EventDesc(TagA));
        REQUIRE(onState.ready);
        REQUIRE(RequireEvent(onState.exec, onState.a, EventDesc(TagA, bad.type)));
        CHECK(onState.FailsWith(EventPayloadTypeTemplate, bad.code));
    }

    EventTree tree(EventDesc(TagA, base, false));
    REQUIRE(tree.ready);
    REQUIRE(RequireEvent(tree.exec, tree.a, EventDesc(Guid{}, base)));
    SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsTagDictionary());
    REQUIRE(templ->Transitions().Size() == 1);
    const StateTreeCompactTransition& transition = templ->Transitions()[0];
    CHECK(transition.requiredEvent.tag.id == TagA && transition.requiredEvent.payloadType == base);
    CHECK(!transition.consumeEventOnSelect);
    const StateTreeCompactState& a = templ->States()[StateNamed(*templ, "A").index];
    CHECK(a.hasRequiredEvent && a.consumeEventOnSelect);
    CHECK(a.requiredEventToEnter.tag.id == Guid{} && a.requiredEventToEnter.payloadType == base);
    const StateTreeCompactState& b = templ->States()[StateNamed(*templ, "B").index];
    CHECK(!b.hasRequiredEvent && !b.consumeEventOnSelect);

    // 태그가 없으면 사전이 필요 없다. 꺼진 전환의 태그는 센다. 쓰지 않는 서술은 보지 않는다.
    StateTreeTransition* data = tree.exec.Get<StateTreeTransition>(tree.transition);
    data->requiredEvent = EventDesc(Guid{}, base);
    templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!templ->NeedsTagDictionary());
    data->requiredEvent = EventDesc(TagA);
    data->transitionEnabled = false;
    templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsTagDictionary());
    CHECK(!templ->States()[StateNamed(*templ, "A").index].hasEventTriggerTransitions);
    data->trigger = Trigger::OnTick;
    data->requiredEvent = EventDesc(TagA, UnknownType);
    tree.exec.Get<StateTreeState>(tree.b)->requiredEventToEnter = EventDesc(TagA, UnknownType);
    templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!templ->NeedsTagDictionary());
    CHECK(templ->Transitions()[0].requiredEvent.tag.id == Guid{});
}

// 전환의 서술과 대상 상태의 서술은 같은 event가 둘 다 맞출 수 있어야 한다(UE
// IsSubsetOfAnotherDesc).
TEST(StateTreeEvents_CompileCompatibility) {
    const Guid none{};
    const Guid base = GeneratedType<TestContextValue>::Id();
    const Guid derived = GeneratedType<TestDerivedContextValue>::Id();
    const Guid other = GeneratedType<TestOtherValue>::Id();
    TestDictionary names;
    REQUIRE(names.built);
    struct Case {
        Guid stateTag;
        Guid stateType;
        Guid transitionTag;
        Guid transitionType;
        bool compatible;
    };

    const Case cases[] = {{TagA, none, TagA, none, true},
                          {TagA, none, TagB, none, false},
                          {none, base, TagA, none, true},
                          {TagA, none, none, base, true},
                          {none, base, none, base, true},
                          {none, derived, none, base, true},
                          {none, base, none, derived, false},
                          {none, other, none, base, false},
                          {TagA, base, TagA, base, true},
                          {TagA, base, TagB, base, false},
                          // 상태가 전환 태그의 하위 태그를 요구해도 거부한다(UE와 같다).
                          {names.Id("Game.Mode"), none, names.Id("Game"), none, false},
                          {names.Id("Game"), none, names.Id("Game.Mode"), none, false},
                          {TagA, other, TagA, base, false}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& item = cases[index];
        EventTree tree(EventDesc(item.transitionTag, item.transitionType));
        REQUIRE(tree.ready);
        REQUIRE(RequireEvent(tree.exec, tree.b, EventDesc(item.stateTag, item.stateType)));
        CheckCase(index, item.compatible ? tree.exec.Build().Get() != nullptr
                                         : tree.FailsWith(EventsIncompatibleTemplate,
                                                          ErrorCode::InvalidArgument));
    }

    // 맞춤은 OnEvent 전환의 대상만 본다: 다른 trigger와, 상태가 아닌 대상은 받는다.
    EventTree tree(EventDesc(TagB));
    REQUIRE(tree.ready);
    REQUIRE(RequireEvent(tree.exec, tree.b, EventDesc(TagA)));
    REQUIRE(!tree.exec.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    StateTreeTransition* data = tree.exec.Get<StateTreeTransition>(tree.transition);
    for (const Type type : {Type::None, Type::Succeeded, Type::Failed}) {
        data->state.linkType = type;
        CHECK(tree.exec.Build().Get() != nullptr);
    }
}

// OnEvent는 다른 trigger와 섞을 수 없다. 상태 마커는 켜진 전환과 켜진 task만 모은다.
TEST(StateTreeEvents_CompileTriggers) {
    for (const Trigger with :
         {Trigger::OnTick, Trigger::OnStateSucceeded, Trigger::OnStateFailed}) {
        EventTree tree(EventDesc(TagA));
        REQUIRE(tree.ready);
        tree.exec.Get<StateTreeTransition>(tree.transition)->trigger =
            static_cast<Trigger>(static_cast<uint8>(Trigger::OnEvent) | static_cast<uint8>(with));
        CHECK(tree.FailsWith(UnsupportedTemplate, ErrorCode::Unsupported));
    }

    EventTree tree(EventDesc(TagA));
    REQUIRE(tree.ready);
    const ObjectHandle onEvents = tree.exec.Task(tree.a, "T");
    const ObjectHandle global = tree.exec.Task(ObjectHandle{}, "GT");
    REQUIRE(!onEvents.IsNull() && !global.IsNull());
    for (const ObjectHandle handle : {onEvents, global}) {
        ProbeTask* task = tree.exec.Get<ProbeTask>(handle);
        task->shouldCallTick = false;
        task->shouldCallTickOnlyOnEvents = true;
    }

    SharedPtr<const StateTreeTemplate> templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    const StateTreeCompactState& a = templ->States()[StateNamed(*templ, "A").index];
    CHECK(a.hasEventTriggerTransitions && !a.hasTickTriggerTransitions);
    CHECK(!a.hasTickTasks && a.hasTickTasksOnlyOnEvents);
    CHECK(!a.cachedRequestTick && a.cachedRequestTickOnlyOnEvents);
    CHECK(!templ->HasGlobalTickTasks() && templ->HasGlobalTickTasksOnlyOnEvents());
    CHECK(!templ->CachedRequestGlobalTick() && templ->CachedRequestGlobalTickOnlyOnEvents());
    const StateTreeCompactState& b = templ->States()[StateNamed(*templ, "B").index];
    CHECK(!b.hasEventTriggerTransitions && !b.hasTickTasksOnlyOnEvents);

    tree.exec.Get<ProbeTask>(onEvents)->taskEnabled = false;
    templ = tree.exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(!templ->States()[StateNamed(*templ, "A").index].hasTickTasksOnlyOnEvents);
}

namespace {

// event 소스 시험의 트리다:
//   evaluator E, 전역 task GT
//   Root(task RT) ─ P[필요 event](매개변수, condition PC, task PT) ─ C(매개변수, condition CC, task
//   CT)
//                 └ S(task ST)
// P의 전환: T1(OnEvent, condition TC1)과 T2(OnTick, condition TC2)가 S로 간다. payload는 둘 다
// TestContextValue다.
struct SourceTree {
    SourceTree() noexcept : exec(1) {
        const StateTreeEventDesc desc = EventDesc(TagA, GeneratedType<TestContextValue>::Id());
        const ObjectHandle root = exec.Root("Root");
        const ObjectHandle p = exec.Child(root, "P");
        const ObjectHandle c = exec.Child(p, "C");
        const ObjectHandle s = exec.Child(root, "S");
        const ObjectHandle first = OnEvent(exec, p, s, desc);
        const ObjectHandle second = exec.Goto(p, Trigger::OnTick, s);
        rootState = StateId(exec, root);
        state = StateId(exec, p);
        onEvent = TransitionId(exec, first);
        onTick = TransitionId(exec, second);
        pParameters = AddParameters(exec, p, StateValue);
        cParameters = AddParameters(exec, c, StateValue);
        evaluator = IdOf<ProbeEvaluator>(exec, exec.Evaluator("E"));
        globalTask = IdOf<ProbeTask>(exec, exec.Task(ObjectHandle{}, "GT"));
        rootTask = IdOf<ProbeTask>(exec, exec.Task(root, "RT"));
        pCondition = IdOf<ProbeCondition>(exec, exec.EnterCondition(p, "PC", true));
        pTaskNode = exec.Task(p, "PT");
        pTask = IdOf<ProbeTask>(exec, pTaskNode);
        cCondition = IdOf<ProbeCondition>(exec, exec.EnterCondition(c, "CC", true));
        cTask = IdOf<ProbeTask>(exec, exec.Task(c, "CT"));
        sTask = IdOf<ProbeTask>(exec, exec.Task(s, "ST"));
        eventCondition = IdOf<ProbeCondition>(exec, exec.TransitionCondition(first, "TC1", true));
        tickCondition = IdOf<ProbeCondition>(exec, exec.TransitionCondition(second, "TC2", true));
        pState = p;
        eventTransition = first;
        ready = exec.scene.registered && RequireEvent(exec, p, desc);
        for (const Guid& id : {rootState, state, onEvent, onTick, pParameters, cParameters,
                               evaluator, globalTask, rootTask, pCondition, pTask, cCondition,
                               cTask, sTask, eventCondition, tickCondition}) {
            ready = ready && id != Guid{};
        }
    }

    // owner의 event payload value → target의 value binding 하나만 두고 빌드한다.
    bool Builds(const Guid& owner, const Guid& target) noexcept {
        exec.Get<StateTree>(exec.tree)->bindings.Clear();
        const bool parameters = target == pParameters || target == cParameters;
        return FeedEvent(exec, owner, target,
                         parameters ? BagValue() : ProbeField(exec, "value")) &&
               exec.scene.Build(exec.tree).IsOk();
    }

    ExecScene exec;
    ObjectHandle pState;
    ObjectHandle pTaskNode;
    ObjectHandle eventTransition;
    Guid rootState;
    Guid state;
    Guid onEvent;
    Guid onTick;
    Guid pParameters;
    Guid cParameters;
    Guid evaluator;
    Guid globalTask;
    Guid rootTask;
    Guid pCondition;
    Guid pTask;
    Guid cCondition;
    Guid cTask;
    Guid sTask;
    Guid eventCondition;
    Guid tickCondition;
    bool ready = false;
};

} // namespace

// 9.4절 표의 줄마다 볼 수 있는 대상과 볼 수 없는 대상이다.
TEST(StateTreeEvents_CompileVisibility) {
    SourceTree tree;
    REQUIRE(tree.ready);
    struct Case {
        Guid owner;
        Guid target;
        // 기대 진단이다(null이면 빌드가 성공한다).
        const char* error;
    };

    const Case cases[] = {// 상태 event → 그 상태의 노드, 자손의 노드와 매개변수.
                          {tree.state, tree.pCondition, nullptr},
                          {tree.state, tree.pTask, nullptr},
                          {tree.state, tree.eventCondition, nullptr},
                          {tree.state, tree.tickCondition, nullptr},
                          {tree.state, tree.cCondition, nullptr},
                          {tree.state, tree.cTask, nullptr},
                          {tree.state, tree.cParameters, nullptr},
                          {tree.state, tree.pParameters, SourceNotUpdatedTemplate},
                          {tree.state, tree.rootTask, SourceNotUpdatedTemplate},
                          {tree.state, tree.sTask, SourceNotUpdatedTemplate},
                          {tree.state, tree.globalTask, SourceNotUpdatedTemplate},
                          {tree.state, tree.evaluator, SourceNotUpdatedTemplate},
                          // 전환 event → 그 전환의 condition.
                          {tree.onEvent, tree.eventCondition, nullptr},
                          {tree.onEvent, tree.tickCondition, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.pCondition, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.pTask, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.cTask, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.pParameters, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.cParameters, SourceNotUpdatedTemplate},
                          {tree.onEvent, tree.globalTask, SourceNotUpdatedTemplate},
                          // 필요 event가 없는 상태와 OnEvent가 아닌 전환은 소스가 없다.
                          {tree.rootState, tree.pTask, SourceNotFoundTemplate},
                          {tree.onTick, tree.tickCondition, SourceNotFoundTemplate}};
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& item = cases[index];
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        const bool built = tree.Builds(item.owner, item.target);
        CheckCase(index, item.error == nullptr
                             ? built && logs.CountContaining(LogLevel::Error, "") == 0
                             : !built && logs.Count(LogLevel::Error, item.error) == 1);
    }

    // 소스 자리는 상태 handle과 전환 번호다.
    REQUIRE(tree.Builds(tree.state, tree.cTask));
    const SharedPtr<const StateTreeTemplate> onState = tree.exec.Build();
    REQUIRE(onState.Get() != nullptr && onState->Copies().Size() == 1);
    CHECK(onState->Copies()[0].sourceHandle.source == Source::StateEventData);
    CHECK(onState->Copies()[0].sourceHandle.state == StateNamed(*onState, "P"));
    REQUIRE(tree.Builds(tree.onEvent, tree.eventCondition));
    const SharedPtr<const StateTreeTemplate> onTransition = tree.exec.Build();
    REQUIRE(onTransition.Get() != nullptr && onTransition->Copies().Size() == 1);
    CHECK(onTransition->Copies()[0].sourceHandle.source == Source::TransitionEventData);
    CHECK(onTransition->Copies()[0].sourceHandle.index ==
          onTransition->FindTransition(tree.onEvent).value);

    // 진단은 event의 주인을 이름으로 부른다.
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(!tree.Builds(tree.state, tree.sTask));
    CHECK(logs.CountContaining(LogLevel::Error, "P event") == 1);
}

// payload 멤버 경로는 서술이 그 형식(또는 파생)을 보장할 때만 받는다.
TEST(StateTreeEvents_CompilePayload) {
    SourceTree tree;
    REQUIRE(tree.ready);
    const Guid base = GeneratedType<TestContextValue>::Id();
    const Guid derived = GeneratedType<TestDerivedContextValue>::Id();
    const Guid other = GeneratedType<TestOtherValue>::Id();
    struct Case {
        Guid described;
        Guid content;
        bool known;
    };

    const Case cases[] = {{base, base, true},     {derived, base, true}, {derived, derived, true},
                          {base, derived, false}, {Guid{}, base, false}, {other, base, false},
                          {base, other, false},   {other, other, true}};
    ExecScene& exec = tree.exec;
    const StateTreeBindingSegment to[] = {ProbeField(exec, "value")};
    for (const bool onState : {true, false}) {
        const Guid owner = onState ? tree.state : tree.onEvent;
        const Guid target = onState ? tree.pTask : tree.eventCondition;
        StateTreeEventDesc& desc =
            onState ? exec.Get<StateTreeState>(tree.pState)->requiredEventToEnter
                    : exec.Get<StateTreeTransition>(tree.eventTransition)->requiredEvent;
        for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            const Case& item = cases[index];
            desc.payloadType = item.described;
            const StateTreeBindingSegment from[] = {
                PayloadSegment(exec, item.content),
                item.content == other     ? FieldSegment<TestOtherValue>(exec, "other")
                : item.content == derived ? FieldSegment<TestDerivedContextValue>(exec, "extra")
                                          : FieldSegment<TestContextValue>(exec, "value")};
            exec.Get<StateTree>(exec.tree)->bindings.Clear();
            REQUIRE(BindPath(exec, StateTreeEventSourceId(owner), Segments(from), target,
                             Segments(to)));
            TreeLogs logs(LogLevel::Warning);
            LogInstallScope installed(logs.logs);
            auto built = exec.scene.Build(exec.tree);
            CheckCase(index, item.known ? built.IsOk()
                                        : !built && built.Error() == ErrorCode::TypeMismatch &&
                                              logs.Count(LogLevel::Error,
                                                         EventPayloadUnknownTemplate) == 1);
        }

        desc.payloadType = base;
    }
}

// event는 읽기 전용이다: 출력 binding은 거부하고 property ref는 받는다(쓰기는 실행이 거부한다 —
// SRD63).
TEST(StateTreeEvents_CompileAccess) {
    SourceTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    {
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        REQUIRE(FeedEvent(exec, tree.state, tree.pTask, ProbeField(exec, "result")));
        auto built = exec.scene.Build(exec.tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, OutputToEventTemplate) == 1);
    }

    exec.Get<StateTree>(exec.tree)->bindings.Clear();
    const PropertyRefData values;
    const Guid reference = AddRefTask(exec, tree.pState, "Ref", values);
    REQUIRE(reference != Guid{});
    REQUIRE(FeedEvent(exec, tree.state, reference, FieldSegment<PropertyRefData>(exec, "count")));
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    REQUIRE(templ->PropertyReferences().Size() == 1);
    CHECK(templ->PropertyReferences()[0].sourceHandle.source == Source::StateEventData);
    CHECK(DefaultsOf<PropertyRefData>(*templ, reference).count.IsBound());

    // payload에 든 ref는 이어 가리킬 수 없다.
    exec.Get<StateTree>(exec.tree)->bindings.Clear();
    exec.Get<StateTreeState>(tree.pState)->requiredEventToEnter.payloadType =
        GeneratedType<PropertyRefData>::Id();
    const StateTreeBindingSegment from[] = {
        PayloadSegment(exec, GeneratedType<PropertyRefData>::Id()),
        FieldSegment<PropertyRefData>(exec, "count")};
    const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(exec, "count")};
    REQUIRE(BindPath(exec, StateTreeEventSourceId(tree.state), Segments(from), reference,
                     Segments(to)));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    auto built = exec.scene.Build(exec.tree);
    REQUIRE(!built);
    CHECK(built.Error() == ErrorCode::Unsupported);
    CHECK(logs.Count(LogLevel::Error, ReferenceInParametersTemplate) == 1);
}

// payload의 묶음 안을 가리키는 ref는 배치가 같을 때만 번호를 나눠 쓴다.
TEST(StateTreeEvents_CompileReferencesThroughBags) {
    SourceTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    TypeRegistry& types = exec.scene.registry.Types();
    const Guid payload = GeneratedType<StateTreeRunParallelStateTreeTaskInstanceData>::Id();
    exec.Get<StateTreeState>(tree.pState)->requiredEventToEnter.payloadType = payload;

    // 두 묶음의 Value는 서술 id·종류·자리가 모두 같다.
    const BagMember narrowMembers[] = {{"Value", PropertyBagPropertyType::Int32}};
    const BagMember wideMembers[] = {{"Value", PropertyBagPropertyType::Int32},
                                     {"Extra", PropertyBagPropertyType::Int32}};
    PropertyBag narrow;
    PropertyBag wide;
    REQUIRE(MakeBag(types, exec.scene.env.allocator, narrowMembers, narrow));
    REQUIRE(MakeBag(types, exec.scene.env.allocator, wideMembers, wide));
    const PropertyRefData values;
    const StateTreeBindingSegment to[] = {FieldSegment<PropertyRefData>(exec, "count")};
    const PropertyBag* const bags[] = {&narrow, &wide, &narrow};
    const StringView names[] = {"First", "Second", "Third"};
    Guid references[3];
    for (usize index = 0; index < 3; ++index) {
        references[index] = AddRefTask(exec, tree.pState, names[index], values);
        const StateTreeBindingSegment from[] = {
            PayloadSegment(exec, payload),
            state_tree_binding_test::Segment(
                state_tree_binding_test::FieldOf(exec.scene, payload, "parameters"),
                StateTreeBindingNoIndex, bags[index]->StructType().Id()),
            BagValue()};
        REQUIRE(references[index] != Guid{});
        REQUIRE(BindPath(exec, StateTreeEventSourceId(tree.state), Segments(from),
                         references[index], Segments(to)));
    }

    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->PropertyReferences().Size() == 2);
    const auto indexOf = [&](usize index) noexcept {
        return DefaultsOf<PropertyRefData>(*templ, references[index]).count.index.value;
    };
    CHECK(indexOf(0) != indexOf(1));
    CHECK(indexOf(0) == indexOf(2));
}

// 같은 에셋을 다시 빌드하면 event 소스의 복사도 같은 순서와 같은 자리다.
TEST(StateTreeEvents_CompileDeterministic) {
    SourceTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    REQUIRE(FeedEvent(exec, tree.onEvent, tree.eventCondition, ProbeField(exec, "value")));
    REQUIRE(FeedEvent(exec, tree.state, tree.cTask, ProbeField(exec, "value")));
    REQUIRE(FeedEvent(exec, tree.state, tree.pTask, ProbeField(exec, "value")));
    const SharedPtr<const StateTreeTemplate> first = exec.Build();
    const SharedPtr<const StateTreeTemplate> second = exec.Build();
    REQUIRE(first.Get() != nullptr && second.Get() != nullptr);
    REQUIRE(first->Copies().Size() == 3 && second->Copies().Size() == 3);
    for (usize index = 0; index < first->Copies().Size(); ++index) {
        CHECK(first->Copies()[index].sourceHandle == second->Copies()[index].sourceHandle);
        CHECK(first->Copies()[index].kind == second->Copies()[index].kind);
    }
}

// event 소스 id도 다른 id와 겹치지 않는다. event가 없으면 그 값은 소스가 아니라 겹쳐도 된다.
TEST(StateTreeEvents_CompileIds) {
    SourceTree tree;
    REQUIRE(tree.ready);
    ExecScene& exec = tree.exec;
    REQUIRE(exec.Build().Get() != nullptr);
    CHECK(StateTreeEventSourceId(tree.state) != StateTreeEventSourceId(tree.onEvent));
    CHECK(StateTreeEventSourceId(StateTreeEventSourceId(tree.state)) == tree.state);

    ProbeTask* task = exec.Get<ProbeTask>(tree.pTaskNode);
    struct Case {
        Guid owner;
        const char* kind;
    };

    for (const Case& item :
         {Case{tree.state, "state event"}, Case{tree.onEvent, "transition event"}}) {
        task->id = StateTreeEventSourceId(item.owner);
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        auto built = exec.scene.Build(exec.tree);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, IdTwiceTemplate) == 1);
        CHECK(logs.CountContaining(LogLevel::Error, item.kind) == 1);
    }

    task->id = StateTreeEventSourceId(tree.state);
    exec.Get<StateTreeState>(tree.pState)->hasRequiredEventToEnter = false;
    CHECK(exec.Build().Get() != nullptr);
    task->id = StateTreeEventSourceId(tree.onTick);
    CHECK(exec.Build().Get() != nullptr);
}

} // namespace state_tree_events_compile_tests_file

} // namespace rocks::test
