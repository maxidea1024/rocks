#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 한 trace 세션 안에서 바뀌는 것의 시험이다(Docs/Design/StateTree 14.5절, SR8b): 차는 정의 버퍼, 긴
// 이름, 채널 끄고 켜기, 기록기 여럿, 나중에 붙은 출력과 snapshot.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_trace_session_tests_file {

namespace {

using namespace state_tree_trace_test;
using Status = StateTreeRunStatus;

// 정의가 정의 버퍼를 넘게 하는 상태 수와 이름 길이다.
constexpr uint32 ManyStates = 90;
constexpr usize LongNameBytes = StateTreeTraceLayout::MaxNameBytes + 200;
constexpr usize SmallDefinitionBytes = 4 * TraceFormat::MaxDefinitionRecordBytes;
constexpr uint32 PumpCount = 4;

// Root[RT] 아래에 이름이 긴 상태가 ManyStates개 있다. 이름은 번호로 시작한다.
struct WideTree : ExecScene {
    WideTree() noexcept : ExecScene(1) {
        const ObjectHandle root = Root("Root");
        ready = scene.registered && !Task(root, "RT").IsNull();
        for (uint32 index = 0; index < ManyStates; ++index) {
            char name[LongNameBytes];
            for (char& letter : name) {
                letter = 'n';
            }

            // 번호가 다르면 이름도 다르다.
            FixedStringBuilder number{Span<char>(name)};
            number.AppendFormat("{}_", index);
            name[number.View().ByteCount()] = 'n';
            ready = ready && !Child(root, StringView(name, LongNameBytes)).IsNull();
        }
    }

    bool ready = false;
};

} // namespace

// 정의 버퍼가 차서 쓰지 못한 정의는 버퍼를 비운 뒤 이어 쓴다. 비우지 못했으면 없는 정의로 센다. 긴
// 이름은 잘린다.
TEST(StateTreeTrace_DefinitionBuffer) {
    WideTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    for (const bool pumps : {true, false}) {
        TraceRun trace(allocator, true, false, SmallDefinitionBytes);
        REQUIRE(trace.ready);
        StateTreeTraceRecorder recorder(allocator);
        ExecRun run(templ, tree.scene.env.allocator);
        REQUIRE(run.ready);
        run.data.SetDebugObserver(&recorder);
        REQUIRE(run.context.Start() == Status::Running);
        for (uint32 index = 0; index < PumpCount; ++index) {
            CHECK(!pumps || trace.session.Pump());
            REQUIRE(run.context.Tick(Step) == Status::Running);
        }

        REQUIRE(run.context.Stop() == Status::Stopped);
        StateTreeRecording recording(allocator);
        REQUIRE(trace.Read(allocator, recording));
        const StateTreeRecordedAsset* const asset = recording.FindAsset(templ->Number());
        REQUIRE(asset != nullptr && asset->stateCount == templ->States().Size());
        CHECK((recording.MissingDefinitions() == 0) == pumps);
        CHECK((asset->states.Size() == asset->stateCount) == pumps);
        for (usize index = 0; index < asset->states.Size(); ++index) {
            const StringView whole =
                templ->StateName(StateTreeStateHandle{static_cast<uint16>(index)});
            const StringView name = asset->states[index].name.View();
            CHECK(name.ByteCount() ==
                      math::Min(whole.ByteCount(), StateTreeTraceLayout::MaxNameBytes) &&
                  whole.StartsWith(name));
        }
    }
}

// 채널을 껐다 켜면 꺼진 동안 바뀐 활성 경로부터 다시 쓴다.
TEST(StateTreeTrace_ChannelToggle) {
    TraceTree tree;
    REQUIRE(tree.ready);
    SystemAllocator allocator;
    TraceRun trace(allocator);
    REQUIRE(trace.ready);
    StateTreeTraceRecorder recorder(allocator);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.data.SetDebugObserver(&recorder);
    REQUIRE(run.context.Start() == Status::Running && run.ActiveIs("Root.A"));
    REQUIRE(trace.Enable(StateTreeTraceLayout::ChannelName, false));
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
    REQUIRE(trace.Enable(StateTreeTraceLayout::ChannelName, true));
    REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 0 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    const Span<const uint32> changes = timeline.PathChanges();
    REQUIRE(changes.Size() == 2);
    CHECK(PathIs(recording, timeline.PathOf(timeline.Events()[changes[0]]), "Root.A"));
    CHECK(PathIs(recording, timeline.PathOf(timeline.Events()[changes[1]]), "Root.B"));
    REQUIRE(run.context.Stop() == Status::Stopped);
}

// 기록기가 여럿이면 정의가 되풀이되지만 읽은 것은 하나다.
TEST(StateTreeTrace_Recorders) {
    TraceTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator allocator;
    TraceRun trace(allocator);
    REQUIRE(trace.ready);
    StateTreeTraceRecorder recorders[] = {StateTreeTraceRecorder(allocator),
                                          StateTreeTraceRecorder(allocator)};
    ExecRun runs[] = {ExecRun(templ, allocator), ExecRun(templ, allocator)};
    uint64 ids[2] = {};
    for (usize index = 0; index < 2; ++index) {
        REQUIRE(runs[index].ready);
        runs[index].data.SetDebugObserver(&recorders[index]);
        REQUIRE(runs[index].context.Start() == Status::Running);
        ids[index] = runs[index].data.DebugId();
    }

    // 번갈아 돌린다.
    for (ExecRun& run : runs) {
        REQUIRE(run.context.Tick(Step) == Status::Running);
    }

    for (ExecRun& run : runs) {
        REQUIRE(run.context.Stop() == Status::Stopped);
    }

    StateTreeRecording recording(allocator);
    REQUIRE(trace.Read(allocator, recording));
    CHECK(recording.LostRecords() == 0 && recording.MissingDefinitions() == 0);
    CHECK(recording.Assets().Size() == 1);
    REQUIRE(recording.Instances().Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const StateTreeTimeline& timeline = recording.Instances()[index];
        CHECK(timeline.Instance() == ids[index] && timeline.PathChanges().Size() == 3);
        CHECK(!timeline.IsRunning());
    }

    CHECK(recording.Instances()[0].Events().Size() == recording.Instances()[1].Events().Size());
}

// 나중에 붙은 출력은 상태가 바뀔 때 실행의 주인과 에셋, 활성 경로를 안다. 그 전에는 모르는 실행으로
// 센다. 정의는 처음부터 안다.
TEST(StateTreeTrace_LateOutput) {
    for (const bool changes : {true, false}) {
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
        if (!changes) {
            REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
        }

        REQUIRE(trace.session.Pump());
        tracetest::MemoryOutput late(allocator);
        REQUIRE(trace.session.AttachCallbackOutput(&tracetest::MemoryOutput::Write, &late));
        REQUIRE(run.context.Tick(Step) == Status::Running && run.ActiveIs("Root.B"));
        trace.Stop();
        REQUIRE(run.context.Stop() == Status::Stopped);

        TraceStreamDecoder decoder(allocator);
        StateTreeRecording recording(allocator);
        REQUIRE(decoder.Decode(late.bytes.View()) && recording.Read(decoder));
        REQUIRE(recording.Instances().Size() == 1 && recording.Assets().Size() == 1);
        CHECK(recording.LostRecords() == 0);
        CHECK(recording.MissingDefinitions() == (changes ? 0u : 1u));
        const StateTreeTimeline& timeline = recording.Instances()[0];
        CHECK(timeline.Asset() == (changes ? run.data.Template()->Number() : 0u));
        CHECK(PathIs(recording, timeline.PathAfter(static_cast<uint32>(timeline.Events().Size())),
                     changes ? "Root.B" : ""));
    }
}

// snapshot 하나로 도는 실행의 주인과 활성 경로를 안다.
TEST(StateTreeTrace_Snapshot) {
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
    tracetest::MemoryOutput snapshot(allocator);
    REQUIRE(trace.session.WriteSnapshot(&tracetest::MemoryOutput::Write, &snapshot));
    TraceStreamDecoder decoder(allocator);
    StateTreeRecording recording(allocator);
    REQUIRE(decoder.Decode(snapshot.bytes.View()) && recording.Read(decoder));
    REQUIRE(recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 0 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.Asset() == run.data.Template()->Number() && timeline.IsRunning());
    CHECK(PathIs(recording, timeline.PathAfter(static_cast<uint32>(timeline.Events().Size())),
                 "Root.B"));
    REQUIRE(run.context.Stop() == Status::Stopped);
}

} // namespace state_tree_trace_session_tests_file

} // namespace rocks::test
#endif
