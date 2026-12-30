#include <AudioAssets/SoundPcm.h>
#include <Base/Guid.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraph/SoundGraphSharedStates.h>
#include <TestSupport/Test.h>

// AU10f9b1 공유 묶음 시험이다(Docs/Design/AudioSystem 3.57.46절 f9b1): 빌더 키 묶음(같은 키는 같은
// 번호, 키 없는 공유 노드는 저마다), 잘못된 키 대상, SharedKeyMismatch, 형식 판 8 왕복·손상(번호
// 차례·같은 번호의 설정 다름), 공유 표는 묶음마다 칸 하나다.
namespace sound_graph_shared_group_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr Guid KeyA{1, 2};
constexpr Guid KeyB{3, 4};
constexpr int32 SameNodeBehavior = 0;
constexpr int32 CompositionBehavior = 1;
// 손상 시험이 바꾸는 묶음 번호다(정규형이면 1이어야 할 자리에 2, 0이어야 할 자리에 0).
constexpr uint8 SkippedGroup = 2;
// 노드 기록에서 종류 문자열 뒤 묶음 번호 칸까지의 byte다(판 u32, ints·floats, firstPin·inputCount·
// outputCount·sourceNode — SoundGraphProgramFormat.cpp 쓰기 순서).
constexpr usize GroupAfterType = 4 + 8 * SoundNodeSettingCount + 16;
// clip 없는 프로그램의 clip 표다.
const Span<const SharedPtr<const SoundPcm>> NoClips{};

// 그래프 입력 Next·Values → Random Get 둘(first·second) → first Index → Float → Audio 출력이다.
struct GroupGraph {
    explicit GroupGraph(Allocator& allocator) noexcept : builder(allocator) {
        values = builder
                     .AddInput("Values", SoundPinType::FloatArray,
                               SoundValue::Of(SoundPinType::FloatArray))
                     .Value();
        next =
            builder.AddInput("Next", SoundPinType::Trigger, SoundValue::Of(SoundPinType::Trigger))
                .Value();
        first = AddRandom(SameNodeBehavior);
        SoundNodeSettings intToFloat;
        intToFloat.ints[0] = static_cast<int32>(SoundPinType::Int);
        intToFloat.ints[1] = static_cast<int32>(SoundPinType::Float);
        SoundNodeSettings floatToAudio;
        floatToAudio.ints[0] = static_cast<int32>(SoundPinType::Float);
        floatToAudio.ints[1] = static_cast<int32>(SoundPinType::Audio);
        toFloat = builder.AddNode("Sound.Convert", intToFloat).Value();
        const uint32 toAudio = builder.AddNode("Sound.Convert", floatToAudio).Value();
        ok = builder.Connect(first, 3, toFloat, 0).IsOk() &&
             builder.Connect(toFloat, 0, toAudio, 0).IsOk() &&
             builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
             builder.ConnectOutput(0, toAudio, 0).IsOk();
    }

    // Random Get 하나를 더한다(Next·In Array를 그래프 입력에 잇는다 — 출력은 쓰지 않아도 된다).
    uint32 AddRandom(int32 behavior) noexcept {
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(SoundPinType::FloatArray);
        settings.ints[1] = behavior;
        const uint32 node = builder.AddNode("Sound.ArrayRandomGet", settings).Value();
        ok = ok && builder.ConnectInput(next, node, 0).IsOk() &&
             builder.ConnectInput(values, node, 2).IsOk();
        return node;
    }

    // Shuffle 하나를 더한다(Next·In Array를 그래프 입력에 잇는다).
    uint32 AddShuffle() noexcept {
        SoundNodeSettings settings;
        settings.ints[0] = static_cast<int32>(SoundPinType::FloatArray);
        const uint32 node = builder.AddNode("Sound.ArrayShuffle", settings).Value();
        ok = ok && builder.ConnectInput(next, node, 0).IsOk() &&
             builder.ConnectInput(values, node, 3).IsOk();
        return node;
    }

    SoundGraphBuilder builder;
    uint32 values = NoSoundSlot;
    uint32 next = NoSoundSlot;
    uint32 first = NoSoundSlot;
    uint32 toFloat = NoSoundSlot;
    bool ok = true;
};

SharedPtr<const SoundGraphProgram> BuildGroups(Allocator& allocator, Guid firstKey, Guid secondKey,
                                               int32 secondBehavior = SameNodeBehavior,
                                               bool secondShuffle = false) noexcept {
    GroupGraph graph(allocator);
    const uint32 second = secondShuffle ? graph.AddShuffle() : graph.AddRandom(secondBehavior);
    const bool keyed = graph.builder.SetSharedKey(graph.first, firstKey).IsOk() &&
                       graph.builder.SetSharedKey(second, secondKey).IsOk();
    SoundGraphBuildError error;
    auto built = graph.builder.Build(allocator, error);
    if (!graph.ok || !keyed || !built) {
        platform::Fatal("Sound graph shared group test program was not built");
    }

    return Move(built.Value());
}

// Random Get 노드 둘의 묶음 번호다(실행 순서 — 공유 칸 없는 노드는 건너뛴다).
void Groups(const SoundGraphProgram& program, uint32& first, uint32& second) noexcept {
    first = NoSoundSlot;
    second = NoSoundSlot;
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        if (node.type->sharedBytes == nullptr) {
            continue;
        }

        (first == NoSoundSlot ? first : second) = node.sharedGroup;
    }
}

// bytes에서 종류 type인 노드 기록의 occurrence번째(0부터) 묶음 번호 칸 위치다(없으면 Size).
usize GroupOffset(const Array<uint8>& bytes, StringView type, uint32 occurrence) noexcept {
    const usize length = type.ByteCount();
    uint32 seen = 0;
    for (usize at = 0; at + 2 + length <= bytes.Size(); ++at) {
        const bool match = bytes[at] == static_cast<uint8>(length & 0xff) &&
                           bytes[at + 1] == static_cast<uint8>(length >> 8) &&
                           platform::MemoryCompare(bytes.Data() + at + 2, type.Data(), length) == 0;
        if (match && seen++ == occurrence) {
            const usize offset = at + 2 + length + GroupAfterType;
            return offset < bytes.Size() ? offset : bytes.Size();
        }
    }

    return bytes.Size();
}

// bytes 사본의 offset byte를 value로 바꿔 읽은 오류다.
ErrorCode ReadPatched(const Array<uint8>& bytes, usize offset, uint8 value,
                      Allocator& allocator) noexcept {
    Array<uint8> copy(allocator);
    if (!copy.TryAppend(bytes.View()) || offset >= copy.Size()) {
        platform::Fatal("Sound graph shared group test bytes were not patched");
    }

    copy[offset] = value;
    return ReadSoundGraphProgram(copy.View(), NoClips, allocator).Error();
}

// 공유 노드 둘의 프로그램 노드 번호다.
void SharedNodes(const SoundGraphProgram& program, uint32& first, uint32& second) noexcept {
    first = NoSoundSlot;
    second = NoSoundSlot;
    for (uint32 index = 0; index < program.Nodes().Size(); ++index) {
        if (program.Nodes()[index].type->sharedBytes != nullptr) {
            (first == NoSoundSlot ? first : second) = index;
        }
    }
}

} // namespace

// 같은 키는 한 묶음, 다른 키·키 없음은 저마다다. 공유 표는 묶음마다 칸 하나다.
TEST(SoundGraph_SharedGroupsByKey) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> same = BuildGroups(allocator, KeyA, KeyA);
    uint32 first = 0;
    uint32 second = 0;
    Groups(*same, first, second);
    CHECK(same->SharedGroupCount() == 1);
    CHECK(first == 0 && second == 0);

    const SharedPtr<const SoundGraphProgram> apart = BuildGroups(allocator, KeyA, KeyB);
    Groups(*apart, first, second);
    CHECK(apart->SharedGroupCount() == 2);
    CHECK(first == 0 && second == 1);

    const SharedPtr<const SoundGraphProgram> none = BuildGroups(allocator, Guid{}, Guid{});
    Groups(*none, first, second);
    CHECK(none->SharedGroupCount() == 2);
    CHECK(first == 0 && second == 1);
    for (const SoundGraphNodeRecord& node : none->Nodes()) {
        CHECK(node.type->sharedBytes != nullptr || node.sharedGroup == NoSoundSlot);
    }

    auto sameStates = SoundGraphSharedStates::TryCreate(*same, allocator);
    auto noneStates = SoundGraphSharedStates::TryCreate(*none, allocator);
    REQUIRE(sameStates && noneStates);
    uint32 left = 0;
    uint32 right = 0;
    SharedNodes(*same, left, right);
    CHECK(sameStates.Value()->Block(left) != nullptr);
    CHECK(sameStates.Value()->Block(left) == sameStates.Value()->Block(right));
    SharedNodes(*none, left, right);
    CHECK(noneStates.Value()->Block(left) != noneStates.Value()->Block(right));
}

// 잘못된 키: 공유 칸 없는 노드에 키 SharedKeyMismatch(키 0은 된다), 없는 노드 PinOutOfRange, 같은
// 키의 설정이 다르면 Build·Check가 SharedKeyMismatch다.
TEST(SoundGraph_SharedKeyRejects) {
    SystemAllocator allocator;
    {
        GroupGraph graph(allocator);
        CHECK(graph.builder.SetSharedKey(graph.toFloat, Guid{}));
        auto keyed = graph.builder.SetSharedKey(graph.toFloat, KeyA);
        CHECK(!keyed && keyed.Error() == ErrorCode::InvalidArgument);
        CHECK(graph.builder.FirstError().code == SoundGraphBuildCode::SharedKeyMismatch);
    }

    {
        GroupGraph graph(allocator);
        auto keyed = graph.builder.SetSharedKey(NoSoundSlot - 1, KeyA);
        CHECK(!keyed && keyed.Error() == ErrorCode::InvalidArgument);
        CHECK(graph.builder.FirstError().code == SoundGraphBuildCode::PinOutOfRange);
    }

    GroupGraph graph(allocator);
    const uint32 second = graph.AddRandom(CompositionBehavior);
    REQUIRE(graph.ok);
    REQUIRE(graph.builder.SetSharedKey(graph.first, KeyA));
    REQUIRE(graph.builder.SetSharedKey(second, KeyA));
    SoundGraphBuildError checked;
    auto check = graph.builder.Check(checked);
    CHECK(!check && check.Error() == ErrorCode::InvalidArgument);
    CHECK(checked.code == SoundGraphBuildCode::SharedKeyMismatch);
    SoundGraphBuildError error;
    auto built = graph.builder.Build(allocator, error);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    CHECK(error.code == SoundGraphBuildCode::SharedKeyMismatch);
}

// 형식 판 8: 묶음 번호가 왕복한다. 번호가 정규형 차례를 건너뜀, 같은 번호의 설정·종류가 다름,
// 공유 칸 없는 종류에 번호가 있음은 CorruptData다.
TEST(SoundGraph_SharedGroupFormat) {
    SystemAllocator allocator;
    const SharedPtr<const SoundGraphProgram> same = BuildGroups(allocator, KeyA, KeyA);
    const SharedPtr<const SoundGraphProgram> apart = BuildGroups(allocator, Guid{}, Guid{});
    const SharedPtr<const SoundGraphProgram> mixed =
        BuildGroups(allocator, Guid{}, Guid{}, CompositionBehavior);
    Array<uint8> sameBytes(allocator);
    Array<uint8> apartBytes(allocator);
    Array<uint8> mixedBytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*same, sameBytes));
    REQUIRE(WriteSoundGraphProgram(*apart, apartBytes));
    REQUIRE(WriteSoundGraphProgram(*mixed, mixedBytes));
    auto read = ReadSoundGraphProgram(sameBytes.View(), NoClips, allocator);
    REQUIRE(read);
    uint32 first = 0;
    uint32 second = 0;
    Groups(*read.Value(), first, second);
    CHECK(read.Value()->SharedGroupCount() == 1);
    CHECK(first == 0 && second == 0);
    auto readApart = ReadSoundGraphProgram(apartBytes.View(), NoClips, allocator);
    REQUIRE(readApart);
    CHECK(readApart.Value()->SharedGroupCount() == 2);

    // 둘째 Random Get의 번호 칸: 같은 키면 0, 키가 없으면 1이다.
    const usize at = GroupOffset(apartBytes, "Sound.ArrayRandomGet", 1);
    REQUIRE(at < apartBytes.Size());
    CHECK(sameBytes[at] == 0 && apartBytes[at] == 1);
    CHECK(ReadPatched(apartBytes, at, SkippedGroup, allocator) == ErrorCode::CorruptData);
    const usize mixedAt = GroupOffset(mixedBytes, "Sound.ArrayRandomGet", 1);
    REQUIRE(mixedAt < mixedBytes.Size() && mixedBytes[mixedAt] == 1);
    CHECK(ReadPatched(mixedBytes, mixedAt, 0, allocator) == ErrorCode::CorruptData);

    // 종류 다름(Random Get·Shuffle에 같은 번호), 공유 칸 없는 Convert에 번호 0.
    const SharedPtr<const SoundGraphProgram> shuffled =
        BuildGroups(allocator, Guid{}, Guid{}, SameNodeBehavior, true);
    Array<uint8> shuffledBytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*shuffled, shuffledBytes));
    REQUIRE(ReadSoundGraphProgram(shuffledBytes.View(), NoClips, allocator));
    const usize shuffleAt = GroupOffset(shuffledBytes, "Sound.ArrayShuffle", 0);
    REQUIRE(shuffleAt < shuffledBytes.Size() && shuffledBytes[shuffleAt] == 1);
    CHECK(ReadPatched(shuffledBytes, shuffleAt, 0, allocator) == ErrorCode::CorruptData);
    const usize convertAt = GroupOffset(apartBytes, "Sound.Convert", 0);
    REQUIRE(convertAt + 3 < apartBytes.Size());
    CHECK(apartBytes[convertAt] == 0xff && apartBytes[convertAt + 3] == 0xff);
    Array<uint8> convert(allocator);
    REQUIRE(convert.TryAppend(apartBytes.View()));
    for (usize index = 0; index < sizeof(uint32); ++index) {
        convert[convertAt + index] = 0;
    }

    CHECK(ReadSoundGraphProgram(convert.View(), NoClips, allocator).Error() ==
          ErrorCode::CorruptData);
}

} // namespace sound_graph_shared_group_tests_file
