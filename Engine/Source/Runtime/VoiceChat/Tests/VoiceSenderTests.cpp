#include <Audio/AudioCaptureStream.h>
#include <Audio/NullAudioCapture.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestCodec.h>
#include <VoiceChat/VoiceSender.h>

// 마이크 소리를 음성 묶음으로 만드는 쪽의 시험이다(Docs/Design/AudioSystem 3.69.4·3.69.9절).
// 마이크는 NullAudioCapture이고 시험 스레드가 소리를 넣는다.
using namespace rocks;
namespace voice_sender_tests_file {

using namespace rocks::voicechat;

namespace {

constexpr float Loud = 0.5f;
constexpr float Quiet = 0.02f;
constexpr float Tolerance = 0.006f;

struct SentPacket {
    VoicePacketHeader header;
    float first = 0.0f;
    float final = 0.0f;
};

class Rig final : public VoicePacketSink {
public:
    explicit Rig(const VoiceSenderSettings& settings, uint32 sampleRate = VoiceSampleRate) noexcept
        : packets(allocator) {
        audio::AudioCaptureRequest request;
        request.sampleRate = sampleRate;
        request.channels = 1;
        audio::AudioCaptureOptions options;
        options.ringMilliseconds = 1000;
        auto backend = UniquePtr<audio::NullAudioCapture>::TryMake(allocator);
        if (!backend) {
            platform::Fatal("Voice test microphone was not created");
        }

        microphone_ = backend.Value().Get();
        auto stream = audio::AudioCaptureStream::TryOpen(
            request, UniquePtr<audio::AudioCaptureBackend>(Move(backend.Value())), {}, options,
            allocator);
        if (!stream) {
            platform::Fatal("Voice test microphone was not opened");
        }

        stream_ = Move(stream.Value());
        auto acquired = stream_->AcquireReader(allocator);
        auto encoder = UniquePtr<testcodec::TestVoiceEncoder>::TryMake(allocator, resets);
        if (!acquired || !encoder) {
            platform::Fatal("Voice test reader was not created");
        }

        reader = Move(acquired.Value());
        auto made = VoiceSender::TryCreate(
            allocator, UniquePtr<VoiceEncoder>(Move(encoder.Value())), settings, 1000, 6);
        if (!made) {
            platform::Fatal("Voice test sender was not created");
        }

        sender = Move(made.Value());
    }

    void OnVoicePacket(Span<const uint8> bytes) noexcept override {
        const auto packet = ParseVoicePacket(bytes);
        REQUIRE(packet);
        SentPacket sent;
        sent.header = packet.Value().header;
        sent.first = testcodec::UnpackSample(packet.Value().payload[0]);
        sent.final = testcodec::UnpackSample(packet.Value().payload[1]);
        REQUIRE(packets.TryPushBack(sent));
    }

    // 마이크가 value를 frames만큼 낸다.
    void Speak(float value, uint32 frames = VoiceFrameSamples) noexcept {
        float samples[480];
        for (float& sample : samples) {
            sample = value;
        }

        while (frames != 0) {
            const uint32 count = math::Min(frames, 480u);
            (void)microphone_->Push(samples, count);
            frames -= count;
        }
    }

    void Update() noexcept {
        CHECK(sender->Update(*reader, *this).IsOk());
    }

    void SpeakAndUpdate(float value, uint32 blocks = 1) noexcept {
        for (uint32 block = 0; block < blocks; ++block) {
            Speak(value);
            Update();
        }
    }

    SystemAllocator allocator;
    uint32 resets = 0;
    Array<SentPacket> packets;
    UniquePtr<audio::AudioCaptureReader> reader;
    UniquePtr<VoiceSender> sender;

private:
    audio::NullAudioCapture* microphone_ = nullptr;
    SharedPtr<audio::AudioCaptureStream> stream_;
};

VoiceSenderSettings OpenMic() noexcept {
    VoiceSenderSettings settings;
    settings.activation = VoiceActivation::OpenMic;
    settings.activationReleaseMilliseconds = 100.0f;
    return settings;
}

} // namespace

TEST(VoiceSender_PushToTalkSendsOnlyWhilePressed) {
    Rig rig({});
    rig.SpeakAndUpdate(Loud, 3);
    CHECK(rig.packets.IsEmpty());

    // 누르기 전에 마이크에 쌓인 소리는 나가지 않는다.
    rig.Speak(0.9f, 500);
    rig.sender->SetTalking(true);
    rig.Update();
    CHECK(rig.packets.IsEmpty());
    rig.SpeakAndUpdate(Loud, 2);
    REQUIRE(rig.packets.Size() == 2);
    CHECK(rig.sender->IsTalking());
    CHECK(rig.packets[0].header.talk == 7);
    CHECK(!rig.packets[0].header.last);
    CHECK(math::IsNearlyEqual(rig.packets[0].first, Loud, Tolerance));
    CHECK(rig.packets[1].header.frame == static_cast<uint16>(rig.packets[0].header.frame + 1));
    CHECK(rig.resets == 1);

    // 놓으면 그때까지의 소리를 0으로 채워 마지막으로 보낸다.
    rig.Speak(Loud, VoiceFrameSamples + 400);
    rig.sender->SetTalking(false);
    rig.Update();
    REQUIRE(rig.packets.Size() == 4);
    CHECK(!rig.packets[2].header.last);
    CHECK(rig.packets[3].header.last);
    CHECK(math::IsNearlyEqual(rig.packets[3].first, Loud, Tolerance));
    CHECK(rig.packets[3].final == 0.0f);
    CHECK(!rig.sender->IsTalking());
    rig.SpeakAndUpdate(Loud, 3);
    CHECK(rig.packets.Size() == 4);
}

TEST(VoiceSender_ReleaseWithoutPendingSoundStillEndsTheTalk) {
    Rig rig({});
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud);
    rig.sender->SetTalking(false);
    rig.Update();
    REQUIRE(rig.packets.Size() == 2);
    CHECK(rig.packets[1].header.last);
    CHECK(rig.packets[1].first == 0.0f);
}

TEST(VoiceSender_PressingAgainStartsANewTalkWithoutRepeatingNumbers) {
    Rig rig({});
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud);
    // 놓고 바로 다시 누른 것을 한 Update가 본다.
    rig.sender->SetTalking(false);
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud, 2);
    REQUIRE(rig.packets.Size() == 4);
    CHECK(rig.packets[1].header.last);
    CHECK(rig.packets[2].header.talk == static_cast<uint8>(rig.packets[1].header.talk + 1));
    for (usize index = 1; index < rig.packets.Size(); ++index) {
        CHECK(rig.packets[index].header.frame ==
              static_cast<uint16>(rig.packets[index - 1].header.frame + 1));
    }
}

TEST(VoiceSender_PushToTalkDoesNotSilenceAQuietVoice) {
    Rig rig({});
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Quiet, 20);
    REQUIRE(rig.packets.Size() == 20);
    CHECK(math::IsNearlyEqual(rig.packets[19].final, Quiet, Tolerance));
}

TEST(VoiceSender_OpenMicFollowsTheLevelAndKeepsTheFirstSound) {
    Rig rig(OpenMic());
    rig.SpeakAndUpdate(Quiet, 5);
    CHECK(rig.packets.IsEmpty());
    rig.SpeakAndUpdate(Loud, 3);
    // 말이 시작되기 바로 앞의 20 ms가 먼저 나가고, 게이트가 그것을 지우지 않는다.
    REQUIRE(rig.packets.Size() == 4);
    CHECK(math::IsNearlyEqual(rig.packets[0].first, Quiet, Tolerance));
    CHECK(rig.packets[0].final > 0.0f);
    CHECK(rig.packets[0].header.frame == 1004);
    CHECK(rig.packets[1].header.frame == 1005);
    CHECK(math::IsNearlyEqual(rig.packets[1].final, Loud, Tolerance));

    // 조용해지면 release 뒤에 끝나고, 그 뒤에는 아무것도 나가지 않는다.
    rig.SpeakAndUpdate(0.0f, 20);
    REQUIRE(rig.packets.Size() > 4);
    CHECK(rig.packets.Size() < 12);
    for (usize index = 0; index < rig.packets.Size(); ++index) {
        CHECK(rig.packets[index].header.last == (index + 1 == rig.packets.Size()));
        CHECK(rig.packets[index].header.talk == rig.packets[0].header.talk);
    }

    // 칸 번호는 쉬는 동안에도 오른다.
    const usize sent = rig.packets.Size();
    rig.SpeakAndUpdate(Loud);
    REQUIRE(rig.packets.Size() == sent + 2);
    CHECK(rig.packets[sent + 1].header.frame == 1000 + 28);
    CHECK(rig.packets[sent].header.talk == static_cast<uint8>(rig.packets[0].header.talk + 1));
    CHECK(rig.resets == 2);
}

TEST(VoiceSender_GateClosesBetweenActivationAndGateThreshold) {
    VoiceSenderSettings settings = OpenMic();
    settings.activationThreshold = 0.05f;
    settings.gateThreshold = 0.3f;
    Rig rig(settings);
    rig.SpeakAndUpdate(Loud, 2);
    // 말은 이어지지만 게이트 문턱 아래라 300 ms에 걸쳐 0이 된다.
    rig.SpeakAndUpdate(0.1f, 40);
    REQUIRE(rig.sender->IsTalking());
    CHECK(rig.packets.Last().final == 0.0f);
    // 50 ms에 걸쳐 다시 열린다.
    rig.SpeakAndUpdate(Loud, 1);
    CHECK(rig.packets.Last().final > 0.1f);
    CHECK(rig.packets.Last().final < 0.3f);
    rig.SpeakAndUpdate(Loud, 2);
    CHECK(math::IsNearlyEqual(rig.packets.Last().final, Loud, Tolerance));
}

TEST(VoiceSender_MuteEndsTheTalkAndForgetsTheSound) {
    Rig rig(OpenMic());
    rig.SpeakAndUpdate(Loud, 2);
    const usize sent = rig.packets.Size();
    rig.sender->SetMuted(true);
    rig.SpeakAndUpdate(Loud, 3);
    REQUIRE(rig.packets.Size() == sent + 1);
    CHECK(rig.packets.Last().header.last);
    CHECK(rig.packets.Last().first == 0.0f);
    CHECK(rig.sender->Level() > 0.4f);

    // 풀면 음소거한 동안의 소리 없이 시작한다.
    rig.sender->SetMuted(false);
    rig.Update();
    rig.SpeakAndUpdate(0.3f);
    REQUIRE(rig.packets.Size() == sent + 2);
    CHECK(math::IsNearlyEqual(rig.packets.Last().final, 0.3f, Tolerance));
}

TEST(VoiceSender_UnmutingDoesNotSendSoundFromBeforeTheMute) {
    Rig rig(OpenMic());
    rig.SpeakAndUpdate(Quiet, 3);
    rig.sender->SetMuted(true);
    rig.SpeakAndUpdate(Quiet, 3);
    rig.sender->SetMuted(false);
    rig.Update();
    rig.SpeakAndUpdate(Loud);
    REQUIRE(rig.packets.Size() == 1);
    CHECK(math::IsNearlyEqual(rig.packets[0].final, Loud, Tolerance));
}

TEST(VoiceSender_UnmutingDropsWhatWasSaidWhileMuted) {
    for (const bool openMic : {false, true}) {
        Rig rig(openMic ? OpenMic() : VoiceSenderSettings{});
        rig.sender->SetTalking(true);
        rig.Update();
        rig.sender->SetMuted(true);
        rig.Speak(0.9f, VoiceFrameSamples + 500);
        rig.Update();
        // 마지막 Update 뒤에도 음소거한 채 말했다.
        rig.Speak(0.9f, 1600);
        rig.sender->SetMuted(false);
        rig.Update();
        CHECK(rig.packets.IsEmpty());
        rig.SpeakAndUpdate(Loud);
        REQUIRE(rig.packets.Size() == 1);
        CHECK(math::IsNearlyEqual(rig.packets[0].first, Loud, 0.02f));
    }
}

TEST(VoiceSender_MutingBrieflyDuringATalkEndsIt) {
    Rig rig({});
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud, 2);
    rig.sender->SetMuted(true);
    rig.Speak(0.9f, VoiceFrameSamples);
    rig.sender->SetMuted(false);
    rig.Update();
    REQUIRE(rig.packets.Size() == 3);
    CHECK(rig.packets[2].header.last);
    CHECK(rig.packets[2].final == 0.0f);
    rig.SpeakAndUpdate(Loud);
    REQUIRE(rig.packets.Size() == 4);
    CHECK(rig.packets[3].header.talk != rig.packets[2].header.talk);
}

TEST(VoiceSender_ShortPressIsSent) {
    // 눌렀다 놓는 사이에 Update가 한 번뿐이어도 그동안의 소리가 나간다.
    for (const uint32 frames : {400u, 1600u}) {
        Rig rig({});
        rig.sender->SetTalking(true);
        rig.Update();
        rig.Speak(Loud, frames);
        rig.sender->SetTalking(false);
        rig.Update();
        REQUIRE(rig.packets.Size() == (frames + VoiceFrameSamples - 1) / VoiceFrameSamples);
        CHECK(math::IsNearlyEqual(rig.packets[0].first, Loud, Tolerance));
        CHECK(rig.packets[rig.packets.Size() - 1].header.last);
        CHECK(!rig.sender->IsTalking());
    }
}

TEST(VoiceSender_BacklogCountsAsTheDiscardOfAPress) {
    Rig rig({});
    rig.Speak(0.9f, 11 * VoiceFrameSamples);
    rig.sender->SetTalking(true);
    rig.Update();
    CHECK(rig.packets.IsEmpty());
    rig.SpeakAndUpdate(Loud);
    CHECK(rig.packets.Size() == 1);
}

TEST(VoiceSender_EndTalkForgetsTheSoundBeforeIt) {
    Rig quiet(OpenMic());
    quiet.SpeakAndUpdate(Quiet, 3);
    quiet.sender->EndTalk(quiet);
    quiet.SpeakAndUpdate(Loud);
    // 앞의 20 ms는 이어진 소리가 아니다.
    REQUIRE(quiet.packets.Size() == 1);

    Rig loud(OpenMic());
    loud.SpeakAndUpdate(Loud, 2);
    loud.sender->EndTalk(loud);
    CHECK(loud.sender->Level() == 0.0f);
    const usize sent = loud.packets.Size();
    loud.SpeakAndUpdate(Quiet, 3);
    CHECK(loud.packets.Size() == sent);
}

TEST(VoiceSender_FirstSoundDoesNotReuseTheLastNumber) {
    Rig rig(OpenMic());
    rig.SpeakAndUpdate(Loud, 2);
    rig.sender->EndTalk(rig);
    rig.SpeakAndUpdate(Quiet);
    rig.SpeakAndUpdate(Loud, 2);
    REQUIRE(rig.packets.Size() >= 4);
    for (usize index = 1; index < rig.packets.Size(); ++index) {
        CHECK(static_cast<int16>(static_cast<uint16>(rig.packets[index].header.frame -
                                                     rig.packets[index - 1].header.frame)) > 0);
    }
}

TEST(VoiceSender_DropsABacklogAndStartsANewTalk) {
    Rig rig({});
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud, 2);
    REQUIRE(rig.packets.Size() == 2);
    const VoicePacketHeader before = rig.packets[1].header;
    // 게임 스레드가 400 ms 멈췄다.
    rig.Speak(Loud, 20 * VoiceFrameSamples);
    rig.Update();
    REQUIRE(rig.packets.Size() == 3);
    CHECK(rig.packets[2].header.last);
    CHECK(rig.sender->Stats().droppedFrames == 20 * VoiceFrameSamples);
    rig.SpeakAndUpdate(Loud);
    REQUIRE(rig.packets.Size() == 4);
    CHECK(rig.packets[3].header.talk == static_cast<uint8>(before.talk + 1));
    CHECK(rig.packets[3].header.frame == static_cast<uint16>(before.frame + 21));
}

TEST(VoiceSender_EndTalkSendsOneLastPacket) {
    Rig rig({});
    rig.sender->EndTalk(rig);
    CHECK(rig.packets.IsEmpty());
    rig.sender->SetTalking(true);
    rig.Update();
    rig.SpeakAndUpdate(Loud);
    rig.sender->EndTalk(rig);
    rig.sender->EndTalk(rig);
    REQUIRE(rig.packets.Size() == 2);
    CHECK(rig.packets[1].header.last);
}

TEST(VoiceSender_GainChangesTheSoundButNotTheLevel) {
    VoiceSenderSettings settings = OpenMic();
    settings.inputGain = 0.5f;
    Rig rig(settings);
    rig.SpeakAndUpdate(0.4f, 3);
    REQUIRE(rig.packets.Size() == 3);
    CHECK(math::IsNearlyEqual(rig.packets.Last().final, 0.2f, Tolerance));
    CHECK(math::IsNearlyEqual(rig.sender->Level(), 0.4f, Tolerance));
}

TEST(VoiceSender_RejectsInvalidArguments) {
    SystemAllocator allocator;
    CHECK(VoiceSender::TryCreate(allocator, {}, {}).Error() == ErrorCode::InvalidArgument);
    Rig rig({});
    VoiceSenderSettings settings;
    settings.inputGain = -1.0f;
    CHECK(rig.sender->SetSettings(settings).Error() == ErrorCode::InvalidArgument);
    Rig slow({}, 16000);
    CHECK(slow.sender->Update(*slow.reader, slow).Error() == ErrorCode::InvalidArgument);
}

} // namespace voice_sender_tests_file
