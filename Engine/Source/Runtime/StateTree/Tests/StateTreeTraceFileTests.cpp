#include "StateTreeTraceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Platform/Memory.h>
#include <TraceAnalysis/Tests/TraceTestWriter.h>

// 직접 만든 파일을 읽는 시험이다(Docs/Design/StateTree 14.6절, SR8b): 스레드 합치기, 붙일 데 없는
// 기록, 깨진 글과 번호, 없는 정의, 어긋난 시각, 되풀이된 경로.
#if !ROCKS_BUILD_RELEASE
namespace rocks::test {

namespace state_tree_trace_file_tests_file {

namespace {

using namespace state_tree_trace_test;
using Layout = StateTreeTraceLayout;
using tracetest::FixedBytes;
using tracetest::TestField;

constexpr uint64 Frequency = 1000;
constexpr uint32 AssetNumber = 7;
constexpr uint32 UnknownAsset = 9;
constexpr uint64 Run = 3;
constexpr uint16 FirstThread = TraceFormat::FirstThreadStreamId;
constexpr uint16 SecondThread = FirstThread + 1;
// 어떤 문자의 첫 byte도 될 수 없다.
constexpr const char* BrokenText = "\xff\xff";

Span<const uint8> Bytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// StateTree 형을 담은 trace 파일을 만든다. 읽는 쪽이 보는 것은 고정부의 크기와 가변 필드의 수다.
class TraceFile {
public:
    explicit TraceFile(Allocator& allocator) noexcept
        : allocator_(allocator), writer_(allocator, Frequency) {
        AddType(AssetId, Layout::AssetType, Layout::AssetFixedBytes, 1, true);
        AddType(StateId, Layout::StateType, Layout::StateFixedBytes, 1, true);
        AddType(InstanceId, Layout::InstanceType, Layout::InstanceFixedBytes, 2, false);
        AddType(EventId, Layout::EventType, Layout::EventFixedBytes, 0, false);
        AddType(PathId, Layout::PathType, Layout::PathFixedBytes, 2, false);
        AddType(MessageId, Layout::MessageType, Layout::MessageFixedBytes, 3, false);
    }

    void Asset(uint32 number, uint16 states, StringView name) noexcept {
        FixedBytes<Layout::AssetFixedBytes> fixed;
        fixed.U32(Layout::AssetNumberOffset, number).U16(Layout::AssetStatesOffset, states);
        const Span<const uint8> parts[] = {Bytes(name)};
        writer_.Record(TraceFormat::DefinitionStreamId, AssetId, fixed.View(), parts);
    }

    void State(uint32 asset, uint16 index, StringView name) noexcept {
        FixedBytes<Layout::StateFixedBytes> fixed;
        fixed.U32(Layout::StateAssetOffset, asset).U16(Layout::StateIndexOffset, index);
        const Span<const uint8> parts[] = {Bytes(name)};
        writer_.Record(TraceFormat::DefinitionStreamId, StateId, fixed.View(), parts);
    }

    void Instance(uint16 thread, uint64 tick, uint64 instance, StringView owner) noexcept {
        FixedBytes<Layout::InstanceFixedBytes> fixed;
        fixed.U64(Layout::DetailTickOffset, tick)
            .U64(Layout::DetailInstanceOffset, instance)
            .U32(Layout::InstanceAssetOffset, AssetNumber);
        const Span<const uint8> parts[] = {Bytes(owner), Bytes("Actor")};
        writer_.Record(thread, InstanceId, fixed.View(), parts);
    }

    void Event(uint16 thread, uint64 tick, Kind kind, uint32 asset = AssetNumber,
               double worldTime = 0.0) noexcept {
        FixedBytes<Layout::EventFixedBytes> fixed;
        fixed.U64(Layout::EventTickOffset, tick)
            .U64(Layout::EventInstanceOffset, Run)
            .U64(Layout::EventWorldTimeOffset, platform::BitCast<uint64>(worldTime))
            .U32(Layout::EventAssetOffset, asset)
            .U8(Layout::EventKindOffset, static_cast<uint8>(kind));
        writer_.Record(thread, EventId, fixed.View());
    }

    // 상태 하나의 경로다.
    void Path(uint16 thread, uint64 tick, uint16 state) noexcept {
        FixedBytes<Layout::PathFixedBytes> fixed;
        fixed.U64(Layout::DetailTickOffset, tick).U64(Layout::DetailInstanceOffset, Run);
        FixedBytes<sizeof(uint32)> assets;
        assets.U32(0, AssetNumber);
        FixedBytes<sizeof(uint16)> states;
        states.U16(0, state);
        const Span<const uint8> parts[] = {assets.View(), states.View()};
        writer_.Record(thread, PathId, fixed.View(), parts);
    }

    void Message(uint16 thread, uint64 tick, uint64 instance, StringView tag) noexcept {
        FixedBytes<Layout::MessageFixedBytes> fixed;
        fixed.U64(Layout::DetailTickOffset, tick).U64(Layout::DetailInstanceOffset, instance);
        const Span<const uint8> parts[] = {Bytes(tag), Bytes("Horn"), Bytes("")};
        writer_.Record(thread, MessageId, fixed.View(), parts);
    }

    bool Read(StateTreeRecording& out) noexcept {
        const Array<uint8> file = writer_.Finish();
        TraceStreamDecoder decoder(allocator_);
        return decoder.Decode(file.View()) && out.Read(decoder).IsOk() && !out.IsTruncated();
    }

private:
    static constexpr uint16 AssetId = 100;
    static constexpr uint16 StateId = 101;
    static constexpr uint16 InstanceId = 102;
    static constexpr uint16 EventId = 103;
    static constexpr uint16 PathId = 104;
    static constexpr uint16 MessageId = 105;

    void AddType(uint16 id, const char* name, usize fixedBytes, usize variables,
                 bool definition) noexcept {
        constexpr TestField Fields[] = {
            {"first", TraceFieldType::String, TraceFormat::VariableFieldOffset},
            {"second", TraceFieldType::String, TraceFormat::VariableFieldOffset},
            {"third", TraceFieldType::String, TraceFormat::VariableFieldOffset}};
        writer_.Schema(id, name, 0, definition ? TraceFormat::TypeFlagDefinition : uint8{0},
                       static_cast<uint16>(fixedBytes), Span<const TestField>(Fields, variables));
    }

    Allocator& allocator_;
    tracetest::TraceTestWriter writer_;
};

} // namespace

// 스레드를 옮긴 실행의 사건을 tick 순으로 잇고, 딸린 기록은 자기 사건에 붙인다.
TEST(StateTreeTraceFile_Threads) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.Asset(AssetNumber, 1, "Tree");
    file.State(AssetNumber, 0, "Root");
    file.Event(FirstThread, 10, Kind::Phase);
    file.Instance(FirstThread, 10, Run, "Guard");
    file.Event(FirstThread, 40, Kind::State);
    file.Event(SecondThread, 20, Kind::ActiveStates);
    file.Path(SecondThread, 20, 0);
    file.Event(SecondThread, 30, Kind::Task);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 0 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.OwnerName() == "Guard" && timeline.OwnerType() == "Actor");
    CHECK(timeline.Asset() == AssetNumber);
    const Kind expected[] = {Kind::Phase, Kind::ActiveStates, Kind::Task, Kind::State};
    const Span<const StateTreeRecordedEvent> events = timeline.Events();
    REQUIRE(events.Size() == 4);
    for (usize index = 0; index < events.Size(); ++index) {
        CHECK(events[index].kind == expected[index]);
        CHECK(events[index].tick == (index + 1) * 10);
    }

    CHECK(PathIs(recording, timeline.PathOf(events[1]), "Root"));
}

// 사건을 잃은 기록은 버리고 센다. 그런 기록만 있는 실행은 없는 것이다.
TEST(StateTreeTraceFile_Orphans) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.Asset(AssetNumber, 1, "Tree");
    file.State(AssetNumber, 0, "Root");
    file.Instance(FirstThread, 5, Run + 1, "Other");
    file.Message(FirstThread, 5, Run + 1, "Tag");
    file.Path(FirstThread, 8, 0);
    file.Event(FirstThread, 10, Kind::ActiveStates);
    file.Instance(FirstThread, 10, Run, "Guard");
    file.Path(FirstThread, 11, 0);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 4 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    REQUIRE(timeline.Instance() == Run && timeline.Events().Size() == 1);
    CHECK(timeline.PathOf(timeline.Events()[0]).IsEmpty() && timeline.PathChanges().IsEmpty());
}

// World 시각이 앞 사건보다 이르거나 유한하지 않은 사건은 버리고 센다. 프레임은 시각 순이다.
TEST(StateTreeTraceFile_WorldTime) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.Asset(AssetNumber, 0, "Tree");
    file.Event(FirstThread, 5, Kind::Phase, AssetNumber,
               platform::PlatformMath::QuietNaN<double>());
    file.Event(FirstThread, 10, Kind::Phase, AssetNumber, 1.0);
    file.Instance(FirstThread, 10, Run, "Guard");
    file.Event(FirstThread, 20, Kind::Phase, AssetNumber,
               platform::PlatformMath::QuietNaN<double>());
    file.Event(FirstThread, 30, Kind::Phase, AssetNumber, 0.5);
    file.Event(FirstThread, 40, Kind::Phase, AssetNumber,
               platform::PlatformMath::Infinity<double>());
    file.Event(FirstThread, 50, Kind::Phase, AssetNumber, 2.0);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 4 && recording.LastWorldTime() == 2.0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    REQUIRE(timeline.Events().Size() == 2 && timeline.Frames().Size() == 2);
    CHECK(timeline.FrameAt(1.5) == &timeline.Frames()[0]);
    CHECK(timeline.FrameAt(2.0) == &timeline.Frames()[1]);
}

// 같은 경로를 다시 알린 사건은 상태 변화가 아니다. 경로는 ActiveStates 사건에 하나만 붙는다.
TEST(StateTreeTraceFile_RepeatedPaths) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.Asset(AssetNumber, 2, "Tree");
    file.State(AssetNumber, 0, "A");
    file.State(AssetNumber, 1, "B");
    file.Event(FirstThread, 10, Kind::ActiveStates);
    file.Instance(FirstThread, 10, Run, "Guard");
    file.Path(FirstThread, 10, 0);
    file.Path(FirstThread, 10, 1);
    file.Event(FirstThread, 20, Kind::ActiveStates);
    file.Path(FirstThread, 20, 0);
    file.Event(FirstThread, 30, Kind::State);
    file.Path(FirstThread, 30, 1);
    file.Event(FirstThread, 40, Kind::ActiveStates);
    file.Path(FirstThread, 40, 1);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    CHECK(recording.LostRecords() == 2 && recording.MissingDefinitions() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    const Span<const StateTreeRecordedEvent> events = timeline.Events();
    const Span<const uint32> changes = timeline.PathChanges();
    REQUIRE(events.Size() == 4 && changes.Size() == 2);
    CHECK(changes[0] == 0 && changes[1] == 3);
    CHECK(PathIs(recording, timeline.PathOf(events[0]), "A"));
    CHECK(PathIs(recording, timeline.PathOf(events[1]), "A"));
    CHECK(timeline.PathOf(events[2]).IsEmpty());
    CHECK(PathIs(recording, timeline.PathAfter(3), "A"));
    CHECK(PathIs(recording, timeline.PathAfter(4), "B"));
}

// 깨진 글은 비우고, 번호가 어긋난 정의는 버린다. 나머지는 그대로 읽는다.
TEST(StateTreeTraceFile_Broken) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.State(AssetNumber, 0, "Early");
    file.Asset(AssetNumber, 2, BrokenText);
    file.State(AssetNumber, 0, "Root");
    file.State(AssetNumber, 1, BrokenText);
    file.State(AssetNumber, 2, "Beyond");
    file.State(AssetNumber, NumericLimits<uint16>::Max(), "Far");
    file.Event(FirstThread, 10, Kind::EventSent);
    file.Instance(FirstThread, 10, Run, BrokenText);
    file.Message(FirstThread, 10, Run, BrokenText);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    // 정의 셋과 글 넷이다.
    CHECK(recording.LostRecords() == 7 && recording.MissingDefinitions() == 0);
    const StateTreeRecordedAsset* const asset = recording.FindAsset(AssetNumber);
    REQUIRE(asset != nullptr && asset->states.Size() == 2);
    CHECK(asset->defined && asset->name.IsEmpty());
    CHECK(asset->states[0].name.View() == "Root");
    CHECK(asset->states[1].defined && asset->states[1].name.IsEmpty());
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.OwnerName().IsEmpty() && timeline.OwnerType() == "Actor");
    const StateTreeRecordedEvent& event = timeline.Events()[0];
    CHECK(event.text.IsEmpty() && timeline.TextOf(event.origin) == "Horn");
}

// 없는 정의를 센다: 에셋, 상태, 실행의 것.
TEST(StateTreeTraceFile_MissingDefinitions) {
    SystemAllocator allocator;
    TraceFile file(allocator);
    file.Asset(AssetNumber, 3, "Tree");
    file.State(AssetNumber, 1, "Middle");
    file.Event(FirstThread, 10, Kind::State);
    file.Event(FirstThread, 20, Kind::State, UnknownAsset);
    StateTreeRecording recording(allocator);
    REQUIRE(file.Read(recording) && recording.Instances().Size() == 1);
    CHECK(recording.MissingDefinitions() == 4 && recording.LostRecords() == 0);
    const StateTreeTimeline& timeline = recording.Instances()[0];
    CHECK(timeline.Asset() == 0 && timeline.OwnerName().IsEmpty() && timeline.Events().Size() == 2);
    const StateTreeRecordedAsset* const unknown = recording.FindAsset(UnknownAsset);
    CHECK(unknown != nullptr && !unknown->defined && unknown->name.IsEmpty());
    CHECK(recording.StateName(AssetNumber, StateTreeStateHandle{1}) == "Middle");
    CHECK(recording.StateName(AssetNumber, StateTreeStateHandle{0}).IsEmpty());

    // 다시 읽으면 처음부터 센다.
    TraceFile empty(allocator);
    REQUIRE(empty.Read(recording));
    CHECK(recording.MissingDefinitions() == 0 && recording.Assets().IsEmpty());
}

} // namespace state_tree_trace_file_tests_file

} // namespace rocks::test
#endif
