#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestCodec.h>
#include <VoiceChat/VoiceReceiver.h>

// 음성 묶음을 받는 쪽의 시험이다(Docs/Design/AudioSystem 3.69.5·3.69.9절). 가짜 codec은 20 ms를
// 상수 하나로 내므로, 낸 소리의 20 ms마다 가운데 표본만 보고 어느 묶음이 나왔는지 안다. 시각은
// 시험이 직접 넣는다.
using namespace rocks;
namespace voice_receiver_tests_file {

using namespace rocks::voicechat;

namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint64 FrameTime = VoiceFrameMilliseconds * Millisecond;
// 시험의 지연은 20 ms 둘이다. 번호가 첫 묶음보다 둘 앞선 묶음이 오면 바로 낸다.
constexpr VoiceReceiverSettings ShortDelay{40, 40};
constexpr float Tolerance = 0.006f;

float ValueOf(uint32 frame) noexcept {
    return static_cast<float>(frame % 50 + 10) / 100.0f;
}

class Rig {
public:
    explicit Rig(const VoiceReceiverSettings& settings = ShortDelay) noexcept : output_(allocator) {
        auto decoder = UniquePtr<testcodec::TestVoiceDecoder>::TryMake(allocator, resets);
        auto made = decoder
                        ? VoiceReceiver::TryCreate(
                              allocator, UniquePtr<VoiceDecoder>(Move(decoder.Value())), settings)
                        : Result<SharedPtr<VoiceReceiver>>::Failure(decoder.Error());
        if (!made) {
            platform::Fatal("Voice test receiver was not created");
        }

        receiver = Move(made.Value());
        generator = NewGenerator();
    }

    UniquePtr<audio::AudioGenerator> NewGenerator() noexcept {
        receiver->BeginPlayback();
        auto made = receiver->CreateGenerator(allocator);
        if (!made) {
            platform::Fatal("Voice test generator was not created");
        }

        return Move(made.Value());
    }

    void PushAt(uint64 arrival, uint16 frame, uint8 talk = 0, bool last = false,
                bool forwardError = true) noexcept {
        uint8 bytes[VoicePacketHeaderBytes + testcodec::TestPayloadBytes] = {};
        WriteVoicePacketHeader({frame, talk, last}, Span<uint8>(bytes));
        bytes[VoicePacketHeaderBytes] = testcodec::PackSample(quiet ? 0.0f : ValueOf(frame));
        bytes[VoicePacketHeaderBytes + 2] =
            testcodec::PackSample(ValueOf(static_cast<uint16>(frame - 1)));
        bytes[VoicePacketHeaderBytes + 3] = forwardError ? 1 : 0;
        if (updateBeforePush) {
            receiver->Update(now);
        }

        CHECK(receiver->Push(Span<const uint8>(bytes), arrival).IsOk());
    }

    void Push(uint16 frame, uint8 talk = 0, bool last = false, bool forwardError = true) noexcept {
        PushAt(now, frame, talk, last, forwardError);
    }

    // frames를 blockFrames씩 낸다. 시각도 그만큼 간다.
    void Render(uint32 frames, uint32 blockFrames = VoiceFrameSamples) noexcept {
        Render(*generator, frames, blockFrames);
    }

    void Render(audio::AudioGenerator& source, uint32 frames, uint32 blockFrames) noexcept {
        output_.Clear();
        if (!output_.TryResize(frames)) {
            platform::Fatal("Voice test output was not allocated");
        }

        for (uint32 done = 0; done < frames;) {
            audio::PlanarView view;
            view.channels[0] = output_.Data() + done;
            view.channelCount = 1;
            view.frameCount = math::Min(blockFrames, frames - done);
            source.Generate(view);
            done += view.frameCount;
        }

        now += static_cast<uint64>(frames) * 1000 * Millisecond / VoiceSampleRate;
    }

    void RenderBlocks(uint32 blocks) noexcept {
        Render(blocks * VoiceFrameSamples);
    }

    // 마지막 Render의 block번째 20 ms 가운데 표본이다.
    float At(uint32 block) const noexcept {
        return output_[static_cast<usize>(block) * VoiceFrameSamples + VoiceFrameSamples / 2];
    }

    bool IsFrame(uint32 block, uint32 frame) const noexcept {
        return math::IsNearlyEqual(At(block), ValueOf(frame), Tolerance);
    }

    bool IsConcealed(uint32 block) const noexcept {
        return math::IsNearlyEqual(At(block), testcodec::ConcealedSample, Tolerance);
    }

    bool IsSilent(uint32 block) const noexcept {
        return At(block) == 0.0f;
    }

    const Array<float>& Output() const noexcept {
        return output_;
    }

    VoiceReceiverStats Stats() const noexcept {
        return receiver->Stats();
    }

    SystemAllocator allocator;
    uint32 resets = 0;
    uint64 now = 1000 * Millisecond;
    bool updateBeforePush = true;
    // 참이면 조용한 묶음을 넣는다.
    bool quiet = false;
    SharedPtr<VoiceReceiver> receiver;
    UniquePtr<audio::AudioGenerator> generator;

private:
    Array<float> output_;
};

} // namespace

TEST(VoiceReceiver_PlaysPacketsInOrderAndStops) {
    Rig rig;
    for (uint16 frame = 100; frame < 106; ++frame) {
        rig.Push(frame, 3, frame == 105);
    }

    CHECK(rig.receiver->IsTalking(rig.now));
    rig.RenderBlocks(8);
    for (uint32 block = 0; block < 6; ++block) {
        CHECK(rig.IsFrame(block, 100 + block));
    }

    CHECK(rig.IsSilent(6));
    CHECK(rig.IsSilent(7));
    CHECK(rig.Stats().decoded == 6);
    CHECK(rig.Stats().concealed == 0);
    CHECK(rig.Stats().starved == 0);
    CHECK(rig.resets == 1);
    CHECK(rig.receiver->Level() == 0.0f);
    CHECK(!rig.receiver->IsTalking(rig.now));
}

TEST(VoiceReceiver_WaitsForTheTargetDelay) {
    Rig rig;
    rig.Push(10);
    rig.RenderBlocks(1);
    CHECK(rig.IsSilent(0));
    rig.Push(11);
    rig.RenderBlocks(1);
    CHECK(rig.IsSilent(0));
    // 둘 앞선 묶음이 오면 낸다.
    rig.Push(12);
    rig.RenderBlocks(3);
    CHECK(rig.IsFrame(0, 10));
    CHECK(rig.IsFrame(1, 11));
    CHECK(rig.IsFrame(2, 12));
}

TEST(VoiceReceiver_StartsAfterTheDelayEvenWithOnePacket) {
    Rig rig;
    rig.Push(10);
    rig.RenderBlocks(3);
    CHECK(rig.IsSilent(0));
    CHECK(rig.IsSilent(1));
    CHECK(rig.IsFrame(2, 10));
}

TEST(VoiceReceiver_OrdersSwappedPacketsAndCountsDuplicates) {
    Rig rig;
    for (const uint16 frame : {uint16{2}, uint16{0}, uint16{1}, uint16{1}, uint16{4}, uint16{3}}) {
        rig.Push(frame, 0, frame == 4);
    }

    rig.RenderBlocks(5);
    for (uint32 block = 0; block < 5; ++block) {
        CHECK(rig.IsFrame(block, block));
    }

    CHECK(rig.Stats().duplicate == 1);
    CHECK(rig.Stats().late == 0);
}

TEST(VoiceReceiver_DropsLatePacketsWithoutChangingTheState) {
    Rig rig;
    for (uint16 frame = 0; frame < 4; ++frame) {
        rig.Push(frame, 0, frame == 3);
    }

    rig.RenderBlocks(5);
    rig.Push(2);
    rig.RenderBlocks(4);
    for (uint32 block = 0; block < 4; ++block) {
        CHECK(rig.IsSilent(block));
    }

    CHECK(rig.Stats().late == 1);
    CHECK(rig.Stats().concealed == 0);
}

TEST(VoiceReceiver_RecoversOneLostPacketFromTheNextOne) {
    Rig rig;
    for (const uint16 frame : {uint16{0}, uint16{1}, uint16{3}, uint16{4}}) {
        rig.Push(frame, 0, frame == 4);
    }

    rig.RenderBlocks(5);
    for (uint32 block = 0; block < 5; ++block) {
        CHECK(rig.IsFrame(block, block));
    }

    CHECK(rig.Stats().recovered == 1);
    CHECK(rig.Stats().decoded == 4);
}

TEST(VoiceReceiver_ConcealsWhenTheNextPacketHasNoForwardError) {
    Rig rig;
    rig.Push(0);
    rig.Push(1);
    rig.Push(3, 0, false, false);
    rig.Push(4, 0, true);
    rig.RenderBlocks(5);
    CHECK(rig.IsConcealed(2));
    CHECK(rig.IsFrame(3, 3));
    CHECK(rig.Stats().recovered == 0);
    CHECK(rig.Stats().concealed == 1);
}

TEST(VoiceReceiver_ConcealsTheFirstOfTwoLostPackets) {
    Rig rig;
    for (const uint16 frame : {uint16{0}, uint16{1}, uint16{4}, uint16{5}}) {
        rig.Push(frame, 0, frame == 5);
    }

    rig.RenderBlocks(6);
    CHECK(rig.IsFrame(1, 1));
    CHECK(rig.IsConcealed(2));
    CHECK(rig.IsFrame(3, 3));
    CHECK(rig.IsFrame(4, 4));
    CHECK(rig.IsFrame(5, 5));
}

TEST(VoiceReceiver_JumpsOverALongLossAndPlaysWhatIsLeft) {
    Rig rig;
    rig.Push(0);
    for (uint16 frame = 9; frame < 12; ++frame) {
        rig.Push(frame, 0, frame == 11);
    }

    rig.RenderBlocks(10);
    CHECK(rig.IsFrame(0, 0));
    for (uint32 block = 1; block < 6; ++block) {
        CHECK(rig.IsConcealed(block));
    }

    CHECK(rig.IsFrame(6, 9));
    CHECK(rig.IsFrame(7, 10));
    CHECK(rig.IsFrame(8, 11));
    CHECK(rig.IsSilent(9));
    CHECK(rig.Stats().skipped == 3);
}

TEST(VoiceReceiver_KeepsPacketsThatAreOnlyLate) {
    // 손실 없이 지연만 60 ms 늘어난다. 기다리며 은닉하고, 온 말은 하나도 버리지 않는다.
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(3);
    CHECK(rig.IsFrame(2, 2));
    rig.RenderBlocks(3);
    for (uint32 block = 0; block < 3; ++block) {
        CHECK(rig.IsConcealed(block));
    }

    for (uint16 frame = 3; frame < 7; ++frame) {
        rig.Push(frame, 0, frame == 6);
    }

    rig.RenderBlocks(5);
    for (uint32 block = 0; block < 4; ++block) {
        CHECK(rig.IsFrame(block, 3 + block));
    }

    CHECK(rig.IsSilent(4));
    CHECK(rig.Stats().late == 0);
    CHECK(rig.Stats().concealed == 0);
    CHECK(rig.Stats().starved == 3);
}

TEST(VoiceReceiver_EndsTheTalkWhenTheLastPacketIsLost) {
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(10);
    CHECK(rig.IsFrame(2, 2));
    for (uint32 block = 3; block < 8; ++block) {
        CHECK(rig.IsConcealed(block));
    }

    CHECK(rig.IsSilent(8));
    CHECK(rig.IsSilent(9));
}

TEST(VoiceReceiver_StartsATalkWhoseFirstPacketIsLost) {
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame, 0, frame == 2);
    }

    rig.RenderBlocks(4);
    // 말 1의 첫 묶음(10)을 잃었다.
    for (uint16 frame = 11; frame < 14; ++frame) {
        rig.Push(frame, 1, frame == 13);
    }

    rig.RenderBlocks(4);
    CHECK(rig.IsFrame(0, 11));
    CHECK(rig.IsFrame(2, 13));
    CHECK(rig.IsSilent(3));
    CHECK(rig.Stats().concealed == 0);
    CHECK(rig.resets == 2);
}

TEST(VoiceReceiver_PlaysTwoTalksThatArrivedTogether) {
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame, 0, frame == 2);
    }

    for (uint16 frame = 3; frame < 6; ++frame) {
        rig.Push(frame, 1, frame == 5);
    }

    rig.RenderBlocks(7);
    for (uint32 block = 0; block < 6; ++block) {
        CHECK(rig.IsFrame(block, block));
    }

    CHECK(rig.IsSilent(6));
    CHECK(rig.resets == 2);
}

TEST(VoiceReceiver_DoesNotMixTalksWhenTheLastPacketIsLost) {
    // 말 0의 마지막 묶음(3)을 잃고 말 1이 바로 이어진다. 말 1의 FEC로 3을 되살리지 않는다.
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame);
    }

    for (uint16 frame = 4; frame < 7; ++frame) {
        rig.Push(frame, 1, frame == 6);
    }

    rig.RenderBlocks(8);
    CHECK(rig.IsFrame(2, 2));
    CHECK(rig.IsConcealed(3));
    CHECK(rig.IsFrame(4, 4));
    CHECK(rig.IsFrame(6, 6));
    CHECK(rig.IsSilent(7));
    CHECK(rig.Stats().recovered == 0);
    // 그 뒤에 온 말 0의 묶음은 늦은 것이다.
    rig.Push(3, 0, true);
    rig.RenderBlocks(1);
    CHECK(rig.IsSilent(0));
    CHECK(rig.Stats().late == 1);
}

TEST(VoiceReceiver_DropsTheTailOfAnEndedTalk) {
    // 말 0이 끝난 것으로 본 바로 뒤에 그 마지막 묶음이 온다. 이미 와 있는 말 1을 밀어내지 않는다.
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame);
    }

    rig.Push(6, 1);
    rig.RenderBlocks(4);
    CHECK(rig.IsConcealed(3));
    rig.Push(4, 0, true);
    rig.Push(7, 1);
    rig.Push(8, 1, true);
    rig.RenderBlocks(4);
    for (uint32 block = 0; block < 3; ++block) {
        CHECK(rig.IsFrame(block, 6 + block));
    }

    CHECK(rig.IsSilent(3));
    CHECK(rig.Stats().late == 1);
}

TEST(VoiceReceiver_CrossesTheFrameNumberWrap) {
    Rig rig;
    uint16 frame = 65533;
    for (uint32 index = 0; index < 6; ++index, ++frame) {
        rig.Push(frame, 0, index == 5);
    }

    rig.RenderBlocks(7);
    for (uint32 block = 0; block < 6; ++block) {
        CHECK(rig.IsFrame(block, static_cast<uint16>(65533 + block)));
    }

    CHECK(rig.IsSilent(6));
}

TEST(VoiceReceiver_AcceptsATalkerThatStartedOver) {
    Rig rig;
    for (uint16 frame = 5000; frame < 5003; ++frame) {
        rig.Push(frame, 4, frame == 5002);
    }

    rig.RenderBlocks(4);
    // 바로 온 뒤진 번호는 늦은 묶음이고, 1초가 지난 뒤에는 새로 시작한 것이다.
    rig.Push(10, 4);
    rig.RenderBlocks(60);
    CHECK(rig.Stats().late == 1);
    CHECK(rig.Stats().restarted == 0);
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame, 4, frame == 2);
    }

    rig.RenderBlocks(4);
    CHECK(rig.IsFrame(0, 0));
    CHECK(rig.IsFrame(2, 2));
    CHECK(rig.Stats().restarted == 1);
}

TEST(VoiceReceiver_ResetsTheDecoderWhenTheTalkerStartedOverWithTheSameTalk) {
    Rig rig;
    for (uint16 frame = 500; frame < 503; ++frame) {
        rig.Push(frame, 4, frame == 502);
    }

    rig.RenderBlocks(60);
    REQUIRE(rig.resets == 1);
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame, 4, frame == 2);
    }

    rig.RenderBlocks(4);
    CHECK(rig.Stats().restarted == 1);
    CHECK(rig.IsFrame(0, 0));
    CHECK(rig.resets == 2);
}

TEST(VoiceReceiver_JumpsForwardAfterALongSilence) {
    Rig rig;
    for (uint16 frame = 0; frame < 3; ++frame) {
        rig.Push(frame, 0, frame == 2);
    }

    rig.RenderBlocks(500);
    for (uint16 frame = 500; frame < 503; ++frame) {
        rig.Push(frame, 1, frame == 502);
    }

    rig.RenderBlocks(4);
    CHECK(rig.IsFrame(0, 500));
    CHECK(rig.IsFrame(2, 502));
    CHECK(rig.IsSilent(3));
    CHECK(rig.Stats().restarted == 0);
    CHECK(rig.Stats().late == 0);
}

TEST(VoiceReceiver_SkipsToTheTargetWhenFarBehind) {
    Rig rig;
    for (uint16 frame = 0; frame < 20; ++frame) {
        rig.Push(frame, 0, frame == 19);
    }

    // 모인 20개가 목표(2)보다 10 넘게 많다. 18개를 버리고 둘을 낸다.
    rig.RenderBlocks(3);
    CHECK(rig.IsFrame(0, 18));
    CHECK(rig.IsFrame(1, 19));
    CHECK(rig.IsSilent(2));
    CHECK(rig.Stats().skipped == 18);
}

TEST(VoiceReceiver_ReturnsTheFirstDelayDuringAPause) {
    // 첫 말은 편차를 몰라 100 ms를 모은다. 고르게 오는 것을 안 뒤에는 말하는 동안에도 조용할 때
    // 목표(40 ms)까지 줄이고, 소리가 나는 동안에는 건드리지 않는다.
    Rig rig({40, 300});
    uint16 frame = 0;
    const auto speak = [&rig, &frame](uint32 blocks) noexcept {
        for (uint32 block = 0; block < blocks; ++block) {
            rig.Push(frame++);
            rig.RenderBlocks(1);
        }
    };

    speak(120);
    CHECK(rig.Stats().targetMilliseconds == 40);
    CHECK(rig.Stats().skipped == 0);
    const uint32 before = rig.Stats().bufferedMilliseconds;
    rig.quiet = true;
    speak(20);
    CHECK(rig.Stats().skipped == 4);
    CHECK(rig.Stats().bufferedMilliseconds + 80 == before);
    rig.quiet = false;
    const uint64 starved = rig.Stats().starved;
    speak(50);
    CHECK(rig.Stats().skipped == 4);
    CHECK(rig.Stats().starved == starved);
    CHECK(rig.Stats().concealed == 0);
}

TEST(VoiceReceiver_KeepsTheDelayThatBurstsNeed) {
    // 80 ms마다 묶음 넷이 한꺼번에 온다. 잠깐 많이 모인 것을 남는 지연으로 보지 않는다.
    Rig rig({80, 80});
    rig.quiet = true;
    for (uint16 burst = 0; burst < 50; ++burst) {
        for (uint16 index = 0; index < 4; ++index) {
            rig.Push(static_cast<uint16>(burst * 4 + index));
        }

        rig.RenderBlocks(4);
    }

    // 시작할 때 목표보다 하나 더 들고 있던 것만 줄인다.
    CHECK(rig.Stats().skipped == 1);
    CHECK(rig.Stats().starved == 0);
}

TEST(VoiceReceiver_CountsPacketsThatDoNotFitInTheRing) {
    Rig rig;
    for (uint16 frame = 0; frame < 70; ++frame) {
        rig.Push(frame);
    }

    CHECK(rig.Stats().overflow == 6);
    CHECK(rig.Stats().received == 70);
    rig.RenderBlocks(1);
    rig.Push(70);
    CHECK(rig.Stats().overflow == 6);
}

TEST(VoiceReceiver_IgnoresMalformedPackets) {
    Rig rig;
    uint8 bytes[VoicePacketHeaderBytes + 1] = {};
    bytes[0] = 0x80;
    CHECK(rig.receiver->Push(Span<const uint8>(bytes), rig.now).Error() == ErrorCode::CorruptData);
    CHECK(rig.receiver->Push(Span<const uint8>(), rig.now).Error() == ErrorCode::CorruptData);
    CHECK(rig.Stats().received == 0);
    CHECK(!rig.receiver->IsTalking(rig.now));
}

TEST(VoiceReceiver_OutputDoesNotDependOnTheBlockSize) {
    constexpr uint32 Frames = 14 * VoiceFrameSamples;
    Rig reference;
    const auto feed = [](Rig& rig) noexcept {
        for (const uint16 frame : {uint16{0}, uint16{1}, uint16{3}, uint16{6}, uint16{7}}) {
            rig.Push(frame, 0, frame == 7);
        }

        rig.Push(9, 1);
    };

    feed(reference);
    reference.Render(Frames, Frames);
    for (const uint32 blockFrames : {1u, 17u, 480u, 1024u, 4096u}) {
        Rig rig;
        feed(rig);
        rig.Render(Frames, blockFrames);
        bool same = true;
        for (uint32 index = 0; index < Frames; ++index) {
            same = same && rig.Output()[index] == reference.Output()[index];
        }

        CHECK(same);
    }
}

TEST(VoiceReceiver_NewGeneratorTakesOver) {
    Rig rig;
    for (uint16 frame = 0; frame < 4; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(2);
    auto old = Move(rig.generator);
    rig.generator = rig.NewGenerator();
    for (uint16 frame = 4; frame < 8; ++frame) {
        rig.Push(frame, 0, frame == 7);
    }

    rig.Render(*old, 2 * VoiceFrameSamples, VoiceFrameSamples);
    CHECK(rig.IsSilent(0));
    CHECK(rig.IsSilent(1));
    // 앞 생성기의 Reset은 새 생성기의 재생을 건드리지 않는다.
    rig.RenderBlocks(1);
    CHECK(rig.IsFrame(0, 4));
    old->Reset();
    rig.RenderBlocks(3);
    CHECK(rig.IsFrame(0, 5));
    CHECK(rig.IsFrame(2, 7));
}

TEST(VoiceReceiver_DropsOldPacketsWhileNotRendered) {
    Rig rig;
    for (uint16 frame = 0; frame < 4; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(1);
    // 재생이 2초 멈춘 동안에도 묶음은 온다.
    uint16 frame = 4;
    for (; frame < 104; ++frame) {
        rig.Push(frame);
        rig.now += FrameTime;
    }

    CHECK(rig.Stats().notRendered > 0);
    CHECK(rig.Stats().overflow == 0);
    CHECK(rig.receiver->IsTalking(rig.now));
    rig.RenderBlocks(3);
    for (uint32 block = 0; block < 3; ++block) {
        CHECK(rig.IsSilent(block));
    }

    for (uint32 index = 0; index < 3; ++index, ++frame) {
        rig.Push(frame, 0, index == 2);
    }

    rig.RenderBlocks(4);
    CHECK(rig.IsFrame(0, 104));
    CHECK(rig.IsFrame(2, 106));
    CHECK(rig.IsSilent(3));
}

TEST(VoiceReceiver_KeepsPlayingAfterTheGameThreadStopped) {
    Rig rig({40, 500});
    for (uint16 frame = 0; frame < 4; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(4);
    // 게임 스레드만 600 ms 멈췄다. 밀린 묶음은 도착한 시각을 지닌 채 한꺼번에 들어온다.
    const uint64 start = rig.now;
    rig.RenderBlocks(30);
    for (uint16 frame = 4; frame < 34; ++frame) {
        rig.PushAt(start + (frame - 4) * FrameTime, frame);
    }

    CHECK(rig.Stats().notRendered == 0);
    rig.RenderBlocks(3);
    CHECK(!rig.IsSilent(2));
    CHECK(rig.Stats().decoded > 4);
}

TEST(VoiceReceiver_NewGeneratorKeepsPacketsAfterAStall) {
    Rig rig;
    rig.Push(0);
    rig.RenderBlocks(1);
    for (uint16 frame = 1; frame < 40; ++frame) {
        rig.Push(frame);
        rig.now += FrameTime;
    }

    REQUIRE(rig.Stats().notRendered > 0);
    // 엔진은 프레임 처음에 Update를 부르고, 묶음이 오면 재생을 다시 만든 뒤 바로 넣는다.
    rig.updateBeforePush = false;
    rig.generator = rig.NewGenerator();
    for (uint16 frame = 40; frame < 43; ++frame) {
        rig.Push(frame, 0, frame == 42);
    }

    rig.RenderBlocks(4);
    CHECK(rig.IsFrame(0, 40));
    CHECK(rig.IsFrame(2, 42));
    CHECK(rig.IsSilent(3));
}

TEST(VoiceReceiver_DoesNotPlayOldSpeechWhenRenderedAgain) {
    Rig rig;
    for (uint16 frame = 0; frame < 4; ++frame) {
        rig.Push(frame);
    }

    rig.RenderBlocks(1);
    // 멈춘 뒤 500 ms 안에 말이 끝나고 더는 묶음이 오지 않는다.
    for (uint16 frame = 4; frame < 20; ++frame) {
        rig.Push(frame, 0, frame == 19);
    }

    rig.now += 30'000 * Millisecond;
    rig.receiver->Update(rig.now);
    rig.RenderBlocks(3);
    for (uint32 block = 0; block < 3; ++block) {
        CHECK(rig.IsSilent(block));
    }
}

TEST(VoiceReceiver_KeepsTheStartOfATalkAfterAShortSilence) {
    // 쉬는 동안 창의 기준은 앞 말의 끝(3)에 서 있다. 그 64칸 경계에 걸친 말도 처음부터 나온다.
    for (uint16 start = 60; start < 72; ++start) {
        Rig rig;
        for (uint16 frame = 0; frame < 3; ++frame) {
            rig.Push(frame, 0, frame == 2);
        }

        rig.RenderBlocks(4);
        uint32 heard = 0;
        for (uint16 index = 0; index < 6; ++index) {
            rig.Push(static_cast<uint16>(start + index), 1, index == 5);
            rig.RenderBlocks(1);
            heard += rig.IsSilent(0) ? 0 : 1;
        }

        for (uint32 block = 0; block < 5; ++block) {
            rig.RenderBlocks(1);
            heard += rig.IsSilent(0) ? 0 : 1;
        }

        CHECK(heard == 6);
        CHECK(rig.Stats().decoded == 9);
    }
}

TEST(VoiceReceiver_KeepsALargeFirstBurst) {
    Rig rig({500, 500});
    for (uint16 frame = 0; frame < 40; ++frame) {
        rig.Push(frame, 0, frame == 39);
    }

    rig.RenderBlocks(1);
    CHECK(rig.Stats().late == 0);
    CHECK(rig.Stats().decoded + rig.Stats().skipped >= 1);
    CHECK(!rig.IsSilent(0));
    rig.RenderBlocks(40);
    CHECK(rig.Stats().decoded + rig.Stats().skipped == 40);
}

TEST(VoiceReceiver_TalkingEndsEvenWhenNotRendered) {
    Rig rig;
    CHECK(!rig.receiver->IsTalking(rig.now));
    rig.Push(0);
    // 목표 지연 40 ms에 100 ms를 더한 때까지다.
    CHECK(rig.receiver->IsTalking(rig.now + 139 * Millisecond));
    CHECK(!rig.receiver->IsTalking(rig.now + 140 * Millisecond));
    rig.Push(1, 0, true);
    CHECK(rig.receiver->IsTalking(rig.now + 59 * Millisecond));
    CHECK(!rig.receiver->IsTalking(rig.now + 60 * Millisecond));
}

TEST(VoiceReceiver_AddsThePlaybackBurstToTheDelay) {
    Rig rig;
    rig.Push(0);
    CHECK(rig.Stats().targetMilliseconds == 40);
    rig.receiver->SetPlaybackBurst(4096);
    rig.Push(1);
    CHECK(rig.Stats().targetMilliseconds == 126);
    rig.receiver->SetPlaybackBurst(48000);
    rig.Push(2);
    CHECK(rig.Stats().targetMilliseconds == 500);
}

TEST(VoiceReceiver_RejectsInvalidSettings) {
    SystemAllocator allocator;
    CHECK(VoiceReceiver::TryCreate(allocator, {}, {}).Error() == ErrorCode::InvalidArgument);
    Rig rig;
    CHECK(rig.receiver->SetSettings({0, 40}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.receiver->SetSettings({60, 40}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.receiver->SetSettings({40, 501}).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.receiver->SetSettings({40, 500}).IsOk());
}

TEST(VoiceReceiver_FollowsClockDriftForThirtyMinutes) {
    // 보내는 시계가 200 ppm 빠르거나 느리다. 30분이면 360 ms가 어긋나지만 지연은 묶이고, 늦어서
    // 버리는 묶음은 없다.
    for (const int64 offset : {int64{4000}, int64{-4000}}) {
        Rig rig;
        uint64 next = rig.now;
        uint16 frame = 0;
        uint32 largest = 0;
        for (uint32 block = 0; block < 90'000; ++block) {
            for (; next <= rig.now;
                 next += static_cast<uint64>(static_cast<int64>(FrameTime) - offset)) {
                rig.PushAt(next, frame++);
            }

            rig.RenderBlocks(1);
            largest = math::Max(largest, rig.Stats().bufferedMilliseconds);
        }

        CHECK(largest <= 40 + 200 + VoiceFrameMilliseconds);
        CHECK(rig.Stats().late == 0);
        CHECK(rig.Stats().overflow == 0);
        CHECK(rig.Stats().starved < 40);
        CHECK(rig.Stats().skipped < 40);
        CHECK(rig.Stats().concealed == 0);
    }
}

} // namespace voice_receiver_tests_file
