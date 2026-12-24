#include <AudioAssets/SoundPcm.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10f2 SoundGraph 프로그램 byte 형식 시험이다(Docs/Design/AudioSystem 3.57.4·3.57.13절):
// 왕복(같은 출력), 손상(magic·잘림·남는 byte·칸 색인) CorruptData, 새 판·모르는 노드 Unsupported,
// clip 수가 다름 InvalidArgument.
using namespace rocks;
namespace sound_graph_format_tests_file {

using namespace rocks::soundgraph;

namespace {

constexpr float FormatRampStep = 1.0e-3f;
constexpr uint32 FormatClipFrames = 300;
// 형식 헤더 안 버전 칸 위치다(magic 4 byte 뒤).
constexpr usize FormatVersionOffset = 4;
// 헤더의 노드 키 수 칸 위치다(bank 칸 수 바로 뒤).
constexpr usize FormatNodeKeyCountOffset = 77;

SharedPtr<const SoundPcm> FormatClip(Allocator& allocator) noexcept {
    auto made = SoundPcm::TryAllocate(allocator, 1, FormatClipFrames, audio::DefaultMixSampleRate);
    if (!made) {
        platform::Fatal("Sound graph format test clip was not allocated");
    }

    Span<float> samples = made.Value()->MutableChannel(0);
    for (uint32 frame = 0; frame < FormatClipFrames; ++frame) {
        samples[frame] = static_cast<float>(frame) * FormatRampStep;
    }

    return SharedPtr<const SoundPcm>(Move(made.Value()));
}

// OnPlay → Clip Player → Gain(파라미터 Volume) → 출력인 그래프다.
SharedPtr<const SoundGraphProgram> FormatGraph(Allocator& allocator,
                                               const SharedPtr<const SoundPcm>& clip,
                                               bool keys = false) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    const uint32 player = builder.AddNode("Sound.ClipPlayer", mono).Value();
    const uint32 gain = builder.AddNode("Sound.Gain", {}).Value();
    SoundValue clipValue = SoundValue::Of(SoundPinType::Clip);
    clipValue.intValue = static_cast<int32>(builder.AddClip(clip).Value());
    const uint32 volume =
        builder.AddInput("Volume", SoundPinType::Float, SoundValue::Float(0.5f)).Value();
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, clipValue).IsOk() &&
                    builder.Connect(player, 10, gain, 0).IsOk() &&
                    builder.ConnectInput(volume, gain, 1).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, gain, 0).IsOk() &&
                    builder.ConnectFinished(player, 1).IsOk() &&
                    (!keys || builder.SetNodeKey(gain, Guid{1, 2}).IsOk());
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    if (!ok || !built) {
        platform::Fatal("Sound graph format test program was not built");
    }

    return built.Value();
}

// 한 블록을 렌더한 출력 사본이다.
void RenderFirstBlock(SharedPtr<const SoundGraphProgram> program, Allocator& allocator,
                      float (&out)[SoundGraphBlockFrames], uint32& finished) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    if (!made) {
        platform::Fatal("Sound graph format test instance was not created");
    }

    made.Value()->RenderBlock();
    made.Value()->RenderBlock();
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        out[frame] = made.Value()->Output(0)[frame];
    }

    finished = made.Value()->FinishedFrame();
}

} // namespace

// 왕복: 쓴 byte를 같은 clip 표로 읽으면 같은 입력 표와 같은 출력이다(두 번째 블록 — OnFinished
// frame 포함). 다시 쓰면 같은 byte다.
TEST(SoundGraph_FormatRoundTrip) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = FormatClip(allocator);
    const SharedPtr<const SoundGraphProgram> original = FormatGraph(allocator, clip);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*original, bytes));
    const SharedPtr<const SoundPcm> clips[] = {clip};
    auto read = ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(clips),
                                      allocator);
    REQUIRE(read);
    CHECK(read.Value()->FindInput("Volume") == original->FindInput("Volume"));
    CHECK(read.Value()->Nodes().Size() == original->Nodes().Size());
    float expected[SoundGraphBlockFrames] = {};
    float actual[SoundGraphBlockFrames] = {};
    uint32 expectedFinished = 0;
    uint32 actualFinished = 0;
    RenderFirstBlock(original, allocator, expected, expectedFinished);
    RenderFirstBlock(read.Value(), allocator, actual, actualFinished);
    bool same = expectedFinished == actualFinished;
    for (uint32 frame = 0; frame < SoundGraphBlockFrames; ++frame) {
        same = same && expected[frame] == actual[frame];
    }

    CHECK(same);
    CHECK(actualFinished == FormatClipFrames - SoundGraphBlockFrames);
    Array<uint8> again(allocator);
    REQUIRE(WriteSoundGraphProgram(*read.Value(), again));
    CHECK(again.Size() == bytes.Size() &&
          platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

// 노드 키(3.60b절): 키를 정하지 않으면 테이블이 비고, 하나라도 정하면 실행 순서의 노드마다
// 하나다(정하지 않은 노드는 0). 왕복이 같고, 노드 수와 다른 키 수는 CorruptData다.
TEST(SoundGraph_FormatNodeKeys) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = FormatClip(allocator);
    const SharedPtr<const SoundPcm> clips[] = {clip};
    const Span<const SharedPtr<const SoundPcm>> table(clips);
    CHECK(FormatGraph(allocator, clip)->NodeKeys().IsEmpty());

    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*FormatGraph(allocator, clip, true), bytes));
    auto read = ReadSoundGraphProgram(bytes.View(), table, allocator);
    REQUIRE(read);
    const Span<const Guid> keys = read.Value()->NodeKeys();
    REQUIRE(keys.Size() == read.Value()->Nodes().Size());
    for (usize index = 0; index < keys.Size(); ++index) {
        const bool gain = read.Value()->Nodes()[index].type->id == StringView("Sound.Gain");
        CHECK(keys[index] == (gain ? Guid{1, 2} : Guid{}));
    }

    REQUIRE(bytes[FormatNodeKeyCountOffset] == keys.Size());
    bytes[FormatNodeKeyCountOffset] = static_cast<uint8>(keys.Size() - 1);
    CHECK(ReadSoundGraphProgram(bytes.View(), table, allocator).Error() == ErrorCode::CorruptData);

    SoundGraphBuilder builder(allocator);
    CHECK(builder.SetNodeKey(0, Guid{1, 2}).Error() == ErrorCode::InvalidArgument);
}

// 같은 키가 둘이면 만들지도 읽지도 않는다(교체가 옛 노드 하나를 두 노드에 잇게 된다).
TEST(SoundGraph_FormatDuplicateNodeKeys) {
    SystemAllocator allocator;
    constexpr Guid Keys[] = {Guid{0x51, 0x61}, Guid{0x52, 0x62}, Guid{0x53, 0x63}};
    const auto build = [&](const Guid& last, SoundGraphBuildError& error) noexcept {
        SoundGraphBuilder builder(allocator);
        for (uint32 index = 0; index < 3; ++index) {
            const uint32 node = builder.AddNode("Sound.Gain", SoundNodeSettings{}).Value();
            CHECK(builder.SetNodeKey(node, index == 2 ? last : Keys[index]));
        }

        CHECK(builder.SetOutputFormat(audio::ChannelLayout::Mono));
        return builder.Build(allocator, error);
    };

    SoundGraphBuildError error;
    CHECK(build(Keys[0], error).Error() == ErrorCode::InvalidArgument);
    CHECK(error.code == SoundGraphBuildCode::DuplicateNodeKey && error.node == 2);

    SoundGraphBuildError none;
    auto built = build(Keys[2], none);
    REQUIRE(built);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*built.Value(), bytes));
    REQUIRE(
        ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator));

    // 마지막 키의 byte를 첫 키로 바꾼다.
    uint32 patched = 0;
    for (usize at = 0; at + 9 <= bytes.Size(); ++at) {
        if (bytes[at] == 0x53 && bytes[at + 1] == 0 && bytes[at + 8] == 0x63) {
            bytes[at] = 0x51;
            bytes[at + 8] = 0x61;
            ++patched;
        }
    }

    REQUIRE(patched == 1);
    CHECK(ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>(), allocator)
              .Error() == ErrorCode::CorruptData);
}

// 손상·판: magic·잘림·남는 byte·칸 색인 CorruptData, 새 판·모르는 노드 Unsupported, clip 수가 다름
// InvalidArgument다.
TEST(SoundGraph_FormatRejects) {
    SystemAllocator allocator;
    const SharedPtr<const SoundPcm> clip = FormatClip(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteSoundGraphProgram(*FormatGraph(allocator, clip), bytes));
    const SharedPtr<const SoundPcm> clips[] = {clip};
    const Span<const SharedPtr<const SoundPcm>> table(clips);
    const auto readWith = [&](const Array<uint8>& data) noexcept {
        return ReadSoundGraphProgram(data.View(), table, allocator).Error();
    };

    Array<uint8> copy(allocator);
    REQUIRE(copy.TryAppend(bytes.View()));
    copy[0] = 'X';
    CHECK(readWith(copy) == ErrorCode::CorruptData);
    copy.Clear();
    REQUIRE(copy.TryAppend(bytes.View()));
    copy[FormatVersionOffset] = static_cast<uint8>(SoundGraphProgramFormatVersion + 1);
    CHECK(readWith(copy) == ErrorCode::Unsupported);
    copy.Clear();
    REQUIRE(copy.TryAppend(bytes.View().Left(bytes.Size() - 3)));
    CHECK(readWith(copy) == ErrorCode::CorruptData);
    copy.Clear();
    REQUIRE(copy.TryAppend(bytes.View()));
    REQUIRE(copy.TryPushBack(0));
    CHECK(readWith(copy) == ErrorCode::CorruptData);

    // 노드 id 한 글자를 바꾸면 모르는 노드다("Sound.ClipPlayer" → "Sound.ClipPlayex").
    copy.Clear();
    REQUIRE(copy.TryAppend(bytes.View()));
    bool patched = false;
    for (usize index = 0; index + 16 <= copy.Size() && !patched; ++index) {
        if (platform::MemoryCompare(copy.Data() + index, "Sound.ClipPlayer", 16) == 0) {
            copy[index + 15] = 'x';
            patched = true;
        }
    }

    REQUIRE(patched);
    CHECK(readWith(copy) == ErrorCode::Unsupported);
    CHECK(ReadSoundGraphProgram(bytes.View(), Span<const SharedPtr<const SoundPcm>>{}, allocator)
              .Error() == ErrorCode::InvalidArgument);
}

} // namespace sound_graph_format_tests_file
