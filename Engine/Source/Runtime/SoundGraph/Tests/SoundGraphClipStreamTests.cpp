#include <Audio/AudioDecoder.h>
#include <AudioTools/AudioEncoder.h>
#include <AudioTools/AudioPlatformDataWriter.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphParameterValue.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <TestSupport/Test.h>

// AU10f5e2 상주 압축 원본 시험이다(Docs/Design/AudioSystem 3.57.34절): PCM16 플랫폼 데이터 clip을
// 제어 쪽에서 디코더 준비한 뒤 Clip Player가 AudioRT에서 디코드해 PCM 원본과 같은 표본(16 bit
// 양자화 안)을 내고, loop는 감기며 이어 나오고, 준비하지 않은 stream clip은 시작하지 못하고 바로
// On Finished다.
namespace sound_graph_clip_stream_tests_file {

using namespace rocks;
using namespace rocks::soundgraph;

namespace {

constexpr uint32 Rate = audio::DefaultMixSampleRate;
constexpr uint32 ClipFrames = 600;
constexpr uint32 Block = SoundGraphBlockFrames;
constexpr float RampStep = 1.0e-3f;
// PCM16 양자화 허용 오차다.
constexpr float Pcm16Tolerance = 1.0f / 16384.0f;
// Clip Player 출력 핀: On Finished 1, 채널 10(3.57.33절).
constexpr uint32 PlayerFinishedPin = 1;
constexpr uint32 PlayerFirstAudioPin = 10;
constexpr uint32 PlayerLoopPin = 5;

float Ramp(uint32 frame) noexcept {
    return static_cast<float>(frame) * RampStep;
}

SharedPtr<const SoundStreamData> MakePcm16Stream(Allocator& allocator) noexcept {
    Array<float> samples(allocator);
    if (!samples.TryResize(ClipFrames)) {
        platform::Fatal("Clip stream test signal allocation failed");
    }

    for (uint32 frame = 0; frame < ClipFrames; ++frame) {
        samples[frame] = Ramp(frame);
    }

    audio::PlanarConstView view;
    view.channelCount = 1;
    view.frameCount = ClipFrames;
    view.channels[0] = samples.Data();
    audio::Pcm16AudioEncoder encoder;
    audio::EncodedAudio encoded(allocator);
    Array<uint8> bytes(allocator);
    if (!encoder.Encode(view, Rate, audio::DefaultAudioChannelMask(1), {}, encoded) ||
        !audio::WriteAudioPlatformData(encoded, audio::AudioPlatformDataOptions{}, bytes)) {
        platform::Fatal("Clip stream test encode failed");
    }

    auto made = SoundStreamData::TryCreate(allocator, bytes.View());
    if (!made) {
        platform::Fatal("Clip stream test stream data was rejected");
    }

    return SharedPtr<const SoundStreamData>(Move(made.Value()));
}

// OnPlay → Clip Player(mono, clip 칸 0, loop 기본값) → 출력 프로그램을 stream clip 표로 읽는다.
SharedPtr<const SoundGraphProgram> StreamProgram(Allocator& allocator,
                                                 const SharedPtr<const SoundStreamData>& stream,
                                                 bool loop) noexcept {
    SoundGraphBuilder builder(allocator);
    SoundNodeSettings mono;
    mono.ints[0] = 1;
    const uint32 player = builder.AddNode("Sound.ClipPlayer", mono).Value();
    SoundValue clip = SoundValue::Of(SoundPinType::Clip);
    clip.intValue = static_cast<int32>(builder.AddClipSlot().Value());
    const bool ok = builder.ConnectInput(SoundGraphOnPlayInput, player, 0).IsOk() &&
                    builder.SetDefault(player, 2, clip).IsOk() &&
                    builder.SetDefault(player, PlayerLoopPin, SoundValue::Bool(loop)).IsOk() &&
                    builder.SetOutputFormat(audio::ChannelLayout::Mono).IsOk() &&
                    builder.ConnectOutput(0, player, PlayerFirstAudioPin).IsOk() &&
                    builder.ConnectFinished(player, PlayerFinishedPin).IsOk();
    SoundGraphBuildError error;
    auto built = builder.Build(allocator, error);
    Array<uint8> bytes(allocator);
    if (!ok || !built || !WriteSoundGraphProgram(*built.Value(), bytes)) {
        platform::Fatal("Clip stream test program was not built");
    }

    const SoundGraphClip table[] = {
        SoundGraphClip{SharedPtr<const SoundPcm>(), SharedPtr<const SoundGraphClipInfo>(), stream}};
    auto read = ReadSoundGraphProgram(bytes.View(), Span<const SoundGraphClip>(table), allocator);
    if (!read) {
        platform::Fatal("Clip stream test program was not read");
    }

    return read.Value();
}

UniquePtr<SoundGraphInstance> MakeInstance(SharedPtr<const SoundGraphProgram> program,
                                           Allocator& allocator, bool prepare) noexcept {
    auto made = SoundGraphInstance::TryCreate(Move(program), SoundNodeEnvironment{}, allocator);
    audio::AudioDecoderTable decoders;
    if (!made || !audio::RegisterBuiltInAudioDecoders(decoders)) {
        platform::Fatal("Clip stream test instance was not created");
    }

    if (prepare) {
        for (const SoundGraphClip& clip : made.Value()->Program().Clips()) {
            if (!made.Value()->PrepareClipStream(clip, decoders)) {
                platform::Fatal("Clip stream test decoder was not prepared");
            }
        }
    }

    return Move(made.Value());
}

} // namespace

// stream clip은 PCM 원본과 같은 표본을 내고(16 bit 안) 끝에서 On Finished다.
TEST(SoundGraph_ClipStreamPlays) {
    SystemAllocator allocator;
    UniquePtr<SoundGraphInstance> instance =
        MakeInstance(StreamProgram(allocator, MakePcm16Stream(allocator), false), allocator, true);
    bool same = true;
    uint32 finished = NoSoundSlot;
    for (uint32 block = 0; block < 3 && finished == NoSoundSlot; ++block) {
        instance->RenderBlock();
        for (uint32 frame = 0; frame < Block; ++frame) {
            const uint32 at = block * Block + frame;
            const float expected = at < ClipFrames ? Ramp(at) : 0.0f;
            same = same && math::Abs(instance->Output(0)[frame] - expected) <= Pcm16Tolerance;
        }

        finished = instance->FinishedFrame() != NoSoundSlot
                       ? block * Block + instance->FinishedFrame()
                       : NoSoundSlot;
    }

    CHECK(same);
    CHECK(finished == ClipFrames);
}

// loop면 끝에서 처음으로 감겨 이어 나온다(디코더가 loop 시작에서 다시 연다).
TEST(SoundGraph_ClipStreamLoops) {
    SystemAllocator allocator;
    UniquePtr<SoundGraphInstance> instance =
        MakeInstance(StreamProgram(allocator, MakePcm16Stream(allocator), true), allocator, true);
    bool same = true;
    for (uint32 block = 0; block < 4; ++block) {
        instance->RenderBlock();
        for (uint32 frame = 0; frame < Block; ++frame) {
            const uint32 at = (block * Block + frame) % ClipFrames;
            same = same && math::Abs(instance->Output(0)[frame] - Ramp(at)) <= Pcm16Tolerance;
        }

        CHECK(instance->FinishedFrame() == NoSoundSlot);
    }

    CHECK(same);
}

// 디코더를 준비하지 않은 stream clip은 시작하지 못한다(무음·바로 On Finished).
TEST(SoundGraph_ClipStreamUnprepared) {
    SystemAllocator allocator;
    UniquePtr<SoundGraphInstance> instance =
        MakeInstance(StreamProgram(allocator, MakePcm16Stream(allocator), false), allocator, false);
    instance->RenderBlock();
    CHECK(instance->FinishedFrame() == 0);
    CHECK(instance->Output(0)[Block - 1] == 0.0f);
}

// 파라미터 값: PCM 없이 stream만 있는 clip도 값에 남는다(단일·배열). 내용 비교는 stream까지 본다 —
// 다른 stream clip을 같다고 보면 엔진이 앞 값을 다시 써 새 clip이 재생되지 않는다.
TEST(SoundGraph_StreamClipParameterValues) {
    SystemAllocator allocator;
    const auto clipOf = [&allocator]() noexcept {
        return SoundGraphClip{SharedPtr<const SoundPcm>(), SharedPtr<const SoundGraphClipInfo>(),
                              MakePcm16Stream(allocator)};
    };
    const SoundGraphClip first = clipOf();
    const SoundGraphClip second = clipOf();
    auto value = SoundGraphParameterValue::MakeClip(allocator, first);
    auto again = SoundGraphParameterValue::MakeClip(allocator, first);
    auto other = SoundGraphParameterValue::MakeClip(allocator, second);
    auto none = SoundGraphParameterValue::MakeClip(allocator, SoundGraphClip{});
    REQUIRE(value && again && other && none);
    REQUIRE(value.Value()->Value().clipValue != nullptr);
    CHECK(value.Value()->Value().clipValue->stream.Get() == first.stream.Get());
    CHECK(value.Value()->SameContent(*again.Value()));
    CHECK(!value.Value()->SameContent(*other.Value()));
    CHECK(!value.Value()->SameContent(*none.Value()));

    const SoundGraphClip forward[] = {first, SoundGraphClip{}, second};
    const SoundGraphClip backward[] = {second, SoundGraphClip{}, first};
    auto array = SoundGraphParameterValue::MakeClipArray(allocator, forward);
    auto same = SoundGraphParameterValue::MakeClipArray(allocator, forward);
    auto swapped = SoundGraphParameterValue::MakeClipArray(allocator, backward);
    REQUIRE(array && same && swapped);
    const SoundValue& held = array.Value()->Value();
    REQUIRE(held.arrayValue != nullptr && held.arrayValue->count == 3);
    const SoundArrayView view = held.arrayValue->View();
    REQUIRE(SoundArrayElement(held.type, view, 0).clipValue != nullptr);
    CHECK(SoundArrayElement(held.type, view, 0).clipValue->stream.Get() == first.stream.Get());
    CHECK(SoundArrayElement(held.type, view, 1).clipValue == nullptr);
    CHECK(array.Value()->SameContent(*same.Value()));
    CHECK(!array.Value()->SameContent(*swapped.Value()));
}

} // namespace sound_graph_clip_stream_tests_file
