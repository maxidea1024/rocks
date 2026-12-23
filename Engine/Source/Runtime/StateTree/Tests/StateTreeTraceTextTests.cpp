#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <StateTreeDebug/StateTreeEventText.h>

// 기록에 딸린 글의 시험이다(Docs/Design/StateTree 14.5·14.6절, SR8b): event의 태그와 payload, 노드
// 값의 JSON과 남기지 못한 까닭, 사건의 글.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_trace_text_tests_file {

namespace {

using namespace state_tree_trace_test;
using state_tree_fixture::BindingTask;
using state_tree_fixture::BindingValues;
using state_tree_fixture::ProbeCondition;
using state_tree_fixture::TestContextObject;
using Status = StateTreeRunStatus;
using Value = StateTreeTraceValueResult;

constexpr int32 SentValue = 7;
// 글이 StateTreeTraceLayout::MaxValueBytes를 넘는 배열이다.
constexpr int32 ManyValues = 20000;
constexpr int32 LongNumber = 12345;

// name 노드의 첫 kind 사건이다. 없으면 null이다.
const StateTreeRecordedEvent* NodeEvent(const StateTreeRecording& recording,
                                        const StateTreeTimeline& timeline, Kind kind,
                                        StringView name) noexcept {
    for (const StateTreeRecordedEvent& event : timeline.Events()) {
        if (event.kind == kind && recording.NodeName(event.asset, event.node) == name) {
            return &event;
        }
    }

    return nullptr;
}

bool Contains(StringView text, StringView part) noexcept {
    return text.Find(part, StringComparison::CaseSensitive) != StringView::NotFound;
}

} // namespace

// event의 태그, origin, payload 형식이다. 사전이 없으면 태그는 id로, registry가 없으면 origin은
// 비운다.
TEST(StateTreeTrace_Messages) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Task(root, "RT").IsNull());
    SystemAllocator allocator;
    StateTreeTraceRecorder full(allocator, &exec.scene.registry, exec.scene.access,
                                &exec.names.dictionary);
    StateTreeTraceRecorder bare(allocator);
    TraceRun trace(allocator);
    REQUIRE(trace.ready);
    for (StateTreeTraceRecorder* const recorder : {&full, &bare}) {
        ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        run.data.SetDebugObserver(recorder);
        REQUIRE(Send(exec, run.context, exec.mode, SentValue));
        REQUIRE(run.context.SendEvent(TagOf(exec.other), {}, exec.scene.N("Horn")));
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording) && recording.Instances().Size() == 2);
    StringBuilder<64> tagId(allocator);
    tagId.AppendFormat("{}", exec.mode);
    for (usize index = 0; index < 2; ++index) {
        const bool named = index == 0;
        const StateTreeTimeline& timeline = recording.Instances()[index];
        const StateTreeRecordedEvent* sent[2] = {};
        usize count = 0;
        for (const StateTreeRecordedEvent& event : timeline.Events()) {
            if (event.kind == Kind::EventSent) {
                REQUIRE(count < 2);
                sent[count++] = &event;
            }
        }

        REQUIRE(count == 2);
        CHECK(timeline.TextOf(sent[0]->text) == (named ? StringView("Game.Mode") : tagId.View()));
        CHECK(Contains(timeline.TextOf(sent[0]->payloadType), "TestContextValue"));
        CHECK(sent[0]->origin.IsEmpty() && sent[1]->payloadType.IsEmpty());
        CHECK(timeline.TextOf(sent[1]->origin) == (named ? StringView("Horn") : StringView()));
    }
}

// 노드 값의 글과, 남기지 못한 까닭이다. 객체 참조는 읽지 않고 handle로 쓴다.
TEST(StateTreeTrace_Data) {
    ExecScene exec(1);
    REQUIRE(exec.scene.registered);
    const ObjectHandle root = exec.Root("Root");
    REQUIRE(!exec.Task(root, "RT").IsNull());
    SystemAllocator allocator;
    ObjectRegistry& registry = exec.scene.registry;
    const ObjectAccessContext& access = exec.scene.access;
    auto package = registry.GetOuter(access, exec.tree);
    REQUIRE(package);
    const ObjectHandle object = asset_test::Make<TestContextObject>(
        registry, GeneratedType<TestContextObject>::Id(), package.Value(), "Peer");
    REQUIRE(!object.IsNull());
    BindingValues values(allocator);
    values.owner = WeakObjectRef<TestContextObject>(object);
    const ObjectHandle bound =
        state_tree_binding_test::BindingNode<BindingTask>(exec.scene, exec.tree, "Bound", &values);
    REQUIRE(!bound.IsNull() && exec.scene.AddTask(root, bound));
    ProbeCondition* const large =
        exec.Get<ProbeCondition>(exec.EnterCondition(root, "Large", true));
    REQUIRE(large != nullptr);
    large->allocatingInstance = true;
    for (int32 index = 0; index < ManyValues; ++index) {
        REQUIRE(large->allocating.payload.TryPushBack(LongNumber));
    }

    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ);
    // 값 채널, registry를 가진 기록기인지, RT 값의 결과다.
    struct DataCase {
        bool values;
        bool registry;
        Value expected;
    };

    constexpr DataCase Cases[] = {{true, true, Value::Written},
                                  {true, false, Value::Unsupported},
                                  {false, true, Value::None}};
    for (const DataCase& item : Cases) {
        TraceRun trace(allocator, true, item.values);
        REQUIRE(trace.ready);
        StateTreeTraceRecorder recorder(allocator, item.registry ? &registry : nullptr, access);
        ExecRun run(templ, exec.scene.env.allocator);
        REQUIRE(run.ready);
        run.data.SetDebugObserver(&recorder);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(run.context.Stop() == Status::Stopped);
        StateTreeRecording recording(allocator);
        REQUIRE(trace.Read(allocator, recording) && recording.Instances().Size() == 1);
        const StateTreeTimeline& timeline = recording.Instances()[0];
        const StateTreeRecordedEvent* const entered =
            NodeEvent(recording, timeline, Kind::Task, "RT");
        const StateTreeRecordedEvent* const peer =
            NodeEvent(recording, timeline, Kind::Task, "Bound");
        const StateTreeRecordedEvent* const tested =
            NodeEvent(recording, timeline, Kind::Condition, "Large");
        REQUIRE(entered != nullptr && peer != nullptr && tested != nullptr);
        CHECK(entered->value == item.expected && peer->value == item.expected);
        const StringView text = timeline.TextOf(entered->text);
        if (item.expected != Value::Written) {
            CHECK(text.IsEmpty() && tested->value == item.expected);
            continue;
        }

        CHECK(Contains(text, "\"value\"") && Contains(text, "\"result\""));
        StringBuilder<128> reference(allocator);
        reference.AppendFormat(":{}.{}", object.slot, object.generation);
        CHECK(Contains(timeline.TextOf(peer->text), reference.View()));
        CHECK(tested->value == Value::TooLarge && tested->text.IsEmpty());
    }
}

// 사건의 영어 글이다. 이름을 모르는 번호는 #으로, 모르는 종류도 글이 있다.
TEST(StateTreeTrace_Describe) {
    TraceTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    TraceRun trace(allocator);
    REQUIRE(trace.ready);
    StateTreeTraceRecorder recorder(allocator);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    REQUIRE(run.context.Stop() == Status::Stopped);
    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording) && recording.Instances().Size() == 1);
    const StateTreeTimeline& timeline = recording.Instances()[0];

    StringBuilder<8192> all(allocator);
    for (const StateTreeRecordedEvent& event : timeline.Events()) {
        REQUIRE(DescribeStateTreeEvent(recording, timeline, event, all));
        all.Append("\n");
    }

    REQUIRE(!all.HasFailed());
    for (const StringView line :
         {"Run started\n", "Begin StartTree\n", "State 'A' Selected\n", "State 'Root' Entering\n",
          "Task 'RT' Entered: Running\n", "Active states: Root.A\n", "Begin TickingTasks 'Root'\n",
          "Task 'AT' Ticked: Running\n", "Transition 'A' -> 'B' Requesting (Normal)\n",
          "Transition 'A' -> 'B' Applying (Normal)\n", "Active states: Root.B\n",
          "Active states: (none)\n", "End StopTree\n", "Run ended: Stopped\n"}) {
        if (!Contains(all.View(), line)) {
            test::RecordFailure(line.Data(), __FILE__, __LINE__);
        }
    }

    // 정의를 잃은 기록이다.
    StateTreeRecordedEvent unknown;
    unknown.kind = Kind::State;
    unknown.type = Type::Entered;
    unknown.asset = 0;
    unknown.state = StateTreeStateHandle{3};
    StringBuilder<128> text(allocator);
    CHECK(DescribeStateTreeEvent(recording, timeline, unknown, text) &&
          text.View() == "State #3 Entered");
    unknown.kind = static_cast<Kind>(200);
    text.Clear();
    CHECK(DescribeStateTreeEvent(recording, timeline, unknown, text) &&
          text.View() == "Unknown event 200");
    CHECK(StateTreeDebugName(static_cast<Type>(200)) == "Unknown");
}

} // namespace state_tree_trace_text_tests_file

} // namespace rocks::test
#endif
