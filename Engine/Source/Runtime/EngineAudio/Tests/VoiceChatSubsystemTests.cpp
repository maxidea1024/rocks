#include "AudioEngineTestSupport.h"

#include <Audio/NullAudioCapture.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestCodec.h>

// 음성 채팅 엔진 연결 시험이다(Docs/Design/AudioSystem 3.69.6·3.69.9절): 가짜 마이크 → 묶음 → 재생
// → Null 출력. 시각은 시험이 움직인다. mono 원본의 Direct 패닝은 양쪽 0.5다.
using namespace rocks;
namespace voice_chat_subsystem_tests_file {

using namespace rocks::engine_audio_test;
using namespace rocks::voicechat;

namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr float InputLevel = 0.5f;
constexpr VoiceTalkerId Friend = 7;
constexpr VoiceTalkerId Stranger = 8;

uint64 testNow = 0;
uint32 testResets = 0;

uint64 TestClock() noexcept {
    return testNow;
}

Result<UniquePtr<VoiceEncoder>> MakeTestEncoder(Allocator& allocator, uint32) noexcept {
    auto made = UniquePtr<testcodec::TestVoiceEncoder>::TryMake(allocator, testResets);
    return made ? Result<UniquePtr<VoiceEncoder>>::Success(
                      UniquePtr<VoiceEncoder>(Move(made.Value())))
                : Result<UniquePtr<VoiceEncoder>>::Failure(made.Error());
}

Result<UniquePtr<VoiceDecoder>> MakeTestDecoder(Allocator& allocator) noexcept {
    auto made = UniquePtr<testcodec::TestVoiceDecoder>::TryMake(allocator, testResets);
    return made ? Result<UniquePtr<VoiceDecoder>>::Success(
                      UniquePtr<VoiceDecoder>(Move(made.Value())))
                : Result<UniquePtr<VoiceDecoder>>::Failure(made.Error());
}

class Rig final : public VoicePacketSink {
public:
    explicit Rig(audio::AudioCapturePermission permitted = audio::AudioCapturePermission::Granted,
                 bool withCodec = true, config::ConfigContext* settings = nullptr) noexcept
        : optionsScope(MakeOptions(permitted)), engine(allocator) {
        testNow = 1000 * Millisecond;
        codecsRegistered_ = withCodec && test::ProcessModules().Services().Register(codecs_).IsOk();
        const EngineSubsystemType types[] = {AudioEngineSubsystemType(), VoiceChatSubsystemType()};
        EngineConfig config;
        config.modules = &test::ProcessModules();
        config.subsystems = types;
        config.fixedFrameDeltaSeconds = 0.01;
        config.settings = settings;
        ready = engine.Initialize(config).IsOk();
        // 엔진이 모듈을 시작하며 Opus가 들어올 수 있다. 시험은 가짜 codec으로 덮는다.
        codecs_.Set(&MakeTestEncoder, &MakeTestDecoder);
        audio = engine.GetSubsystem<AudioEngineSubsystem>();
        voice = engine.GetSubsystem<VoiceChatSubsystem>();
        if (voice != nullptr) {
            voice->SetClock(&TestClock);
            voice->SetPacketSink(this);
        }
    }

    ~Rig() {
        (void)engine.Shutdown();
        if (codecsRegistered_) {
            (void)test::ProcessModules().Services().Unregister(codecs_);
        }
    }

    void OnVoicePacket(Span<const uint8> bytes) noexcept override {
        const auto packet = ParseVoicePacket(bytes);
        REQUIRE(packet);
        ++sent;
        last = packet.Value().header;
    }

    // 10 ms 프레임 하나다. speak면 마이크에 소리를 넣고, 출력의 왼쪽 최대를 돌려준다.
    float Frame(float speak = 0.0f) noexcept {
        if (audio::NullAudioCapture* backend = host.LastBackend();
            backend != nullptr && voice->InputState() == VoiceInputState::Open) {
            float samples[VoiceFrameSamples / 2];
            for (float& sample : samples) {
                sample = speak;
            }

            (void)backend->Push(samples, VoiceFrameSamples / 2);
        }

        float output[VoiceFrameSamples] = {};
        audio->Device()->NullOutput()->CaptureTo(Span<float>(output));
        CHECK(engine.RunFrame());
        testNow += 10 * Millisecond;
        PumpDevice(audio, VoiceFrameSamples / 2);
        float peak = 0.0f;
        for (usize index = 0; index < VoiceFrameSamples; index += 2) {
            peak = math::Max(peak, math::Abs(output[index]));
        }

        return peak;
    }

    float Frames(uint32 count, float speak = 0.0f) noexcept {
        float peak = 0.0f;
        for (uint32 frame = 0; frame < count; ++frame) {
            peak = math::Max(peak, Frame(speak));
        }

        return peak;
    }

    Result<void> Submit(VoiceTalkerId talker, uint16 frame, uint8 talk, bool lastPacket = false,
                        float value = InputLevel, uint64 arrival = 0) noexcept {
        uint8 bytes[VoicePacketHeaderBytes + testcodec::TestPayloadBytes] = {};
        WriteVoicePacketHeader({frame, talk, lastPacket}, Span<uint8>(bytes));
        bytes[VoicePacketHeaderBytes] = testcodec::PackSample(value);
        bytes[VoicePacketHeaderBytes + 2] = testcodec::PackSample(value);
        bytes[VoicePacketHeaderBytes + 3] = 1;
        return voice->SubmitPacket(talker, Span<const uint8>(bytes),
                                   arrival != 0 ? arrival : testNow);
    }

    // talker가 frames개(20 ms씩) 말한다. 들린 최대를 돌려준다.
    float Speak(VoiceTalkerId talker, uint16 first, uint32 frames, uint8 talk) noexcept {
        float peak = 0.0f;
        for (uint32 frame = 0; frame < frames; ++frame) {
            CHECK(Submit(talker, static_cast<uint16>(first + frame), talk, frame + 1 == frames));
            peak = math::Max(peak, Frames(2));
        }

        return peak;
    }

    SystemAllocator allocator;
    audio::NullAudioCapturePermission permission;
    audio::NullAudioCaptureHost host{permission};
    audio::AudioCaptureBackendRegistry capture;
    HostOptionsScope optionsScope;
    Engine engine;
    AudioEngineSubsystem* audio = nullptr;
    VoiceChatSubsystem* voice = nullptr;
    bool ready = false;
    uint32 sent = 0;
    VoicePacketHeader last;

private:
    // 앞에 선언한 마이크 등록부를 채워 호스트 선택값을 만든다.
    AudioEngineHostOptions MakeOptions(audio::AudioCapturePermission permitted) noexcept {
        permission.SetState(permitted);
        host.Register(capture);
        AudioEngineHostOptions options = DeterministicOptions(true);
        options.captureRegistry = &capture;
        return options;
    }

    VoiceCodecRegistry codecs_;
    bool codecsRegistered_ = false;
};

} // namespace

TEST(EngineVoiceChat_SendsTheMicrophoneWhileTalking) {
    Rig rig;
    REQUIRE(rig.ready);
    CHECK(rig.voice->InputState() == VoiceInputState::Stopped);
    REQUIRE(rig.voice->StartVoice());
    CHECK(rig.voice->InputState() == VoiceInputState::Open);
    (void)rig.Frames(10, InputLevel);
    CHECK(rig.sent == 0);
    CHECK(rig.voice->LocalLevel() > 0.4f);

    rig.voice->SetTalking(true);
    (void)rig.Frames(11, InputLevel);
    CHECK(rig.sent >= 4);
    CHECK(rig.voice->IsTalking());
    CHECK(!rig.last.last);
    rig.voice->SetTalking(false);
    (void)rig.Frame(InputLevel);
    CHECK(rig.last.last);
    CHECK(!rig.voice->IsTalking());

    // 말하는 중에 닫으면 마지막 묶음이 나간다. 다시 열면 번호가 이어진다.
    rig.voice->SetTalking(true);
    (void)rig.Frames(9, InputLevel);
    REQUIRE(!rig.last.last);
    rig.voice->StopVoice();
    CHECK(rig.last.last);
    CHECK(rig.voice->InputState() == VoiceInputState::Stopped);
    CHECK(rig.voice->LocalLevel() == 0.0f);
    const VoicePacketHeader closed = rig.last;
    REQUIRE(rig.voice->StartVoice());
    (void)rig.Frames(6, InputLevel);
    CHECK(static_cast<uint16>(rig.last.frame - closed.frame) < 10);
    CHECK(rig.last.frame != closed.frame);
    CHECK(rig.last.talk != closed.talk);
}

TEST(EngineVoiceChat_MuteAndBackgroundStopTheMicrophone) {
    Rig rig;
    REQUIRE(rig.ready);
    rig.voice->SetMuted(true);
    REQUIRE(rig.voice->StartVoice());
    rig.voice->SetTalking(true);
    (void)rig.Frames(10, InputLevel);
    CHECK(rig.sent == 0);
    rig.voice->SetMuted(false);
    (void)rig.Frames(6, InputLevel);
    REQUIRE(rig.sent > 0);
    REQUIRE(!rig.last.last);

    rig.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredBackground);
    CHECK(rig.last.last);
    const uint32 sent = rig.sent;
    rig.engine.DispatchAppLifecycleEvent(platform::AppLifecycleEvent::EnteredForeground);
    // 돌아와도 단추를 다시 눌러야 말한다.
    (void)rig.Frames(6, InputLevel);
    CHECK(rig.sent == sent);
}

TEST(EngineVoiceChat_WaitsForTheMicrophonePermission) {
    Rig rig(audio::AudioCapturePermission::NotDetermined);
    REQUIRE(rig.ready);
    REQUIRE(rig.voice->StartVoice());
    CHECK(rig.voice->InputState() == VoiceInputState::WaitingForPermission);
    (void)rig.Frames(3);
    CHECK(rig.voice->InputState() == VoiceInputState::WaitingForPermission);
    rig.permission.SetState(audio::AudioCapturePermission::Granted);
    (void)rig.Frame();
    CHECK(rig.voice->InputState() == VoiceInputState::Open);
}

TEST(EngineVoiceChat_ReportsADeniedMicrophone) {
    Rig denied(audio::AudioCapturePermission::Denied);
    REQUIRE(denied.ready);
    CHECK(denied.voice->StartVoice().Error() == ErrorCode::PermissionDenied);
    CHECK(denied.voice->InputState() == VoiceInputState::Denied);
}

TEST(EngineVoiceChat_NeedsACodec) {
    Rig rig(audio::AudioCapturePermission::Granted, false);
    REQUIRE(rig.ready);
    CHECK(rig.voice->StartVoice().Error() == ErrorCode::Unsupported);
    CHECK(rig.Submit(Friend, 0, 0).Error() == ErrorCode::Unsupported);
}

TEST(EngineVoiceChat_PlaysATalkerAndReportsIt) {
    Rig rig;
    REQUIRE(rig.ready);
    uint32 started = 0;
    uint32 ended = 0;
    auto callback = VoiceTalkCallback::TryCreate(
        rig.allocator, [&started, &ended](const VoiceTalkEvent& event) noexcept {
            CHECK(event.talker == Friend);
            ++(event.talking ? started : ended);
        });
    REQUIRE(callback);
    rig.voice->SetTalkCallback(Move(callback.Value()));
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 100, 12, 1), InputLevel * 0.5f, 0.01f));
    CHECK(started == 1);
    CHECK(rig.voice->TalkerCount() == 1);
    (void)rig.Frames(30);
    CHECK(ended == 1);
    CHECK(!rig.voice->IsTalkerTalking(Friend));
    CHECK(rig.voice->TalkerLevel(Friend) == 0.0f);

    // 1초 조용하면 재생을 멈춰 voice를 비우고, 다음 말은 처음부터 들린다.
    (void)rig.Frames(100);
    REQUIRE(rig.Frames(10) == 0.0f);
    CHECK(rig.audio->ControlStats().activeVoices == 0);
    CHECK(rig.voice->TalkerCount() == 1);
    CHECK(rig.Speak(Friend, 300, 12, 2) > 0.2f);
    CHECK(started == 2);

    // 60초 조용하면 자리를 놓는다.
    (void)rig.Frames(30);
    testNow += 61'000 * Millisecond;
    (void)rig.Frame();
    CHECK(rig.voice->TalkerCount() == 0);
    CHECK(ended == 2);
}

TEST(EngineVoiceChat_ShortTalkAfterSilenceIsHeard) {
    Rig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.Speak(Friend, 0, 12, 1) > 0.2f);
    // 재생이 멈춘 뒤의 첫 묶음도 새 재생이 낸다. 묶음이 둘이면 잃은 첫 묶음을 둘째가 되살려
    // 드러나지 않는다.
    (void)rig.Frames(200);
    REQUIRE(rig.Frames(10) == 0.0f);
    float peak = rig.Speak(Friend, 400, 1, 2);
    peak = math::Max(peak, rig.Frames(40));
    CHECK(math::IsNearlyEqual(peak, InputLevel * 0.5f, 0.01f));
}

TEST(EngineVoiceChat_ForgettingATalkerEndsTheTalk) {
    Rig rig;
    REQUIRE(rig.ready);
    uint32 started = 0;
    uint32 ended = 0;
    auto callback = VoiceTalkCallback::TryCreate(
        rig.allocator, [&started, &ended](const VoiceTalkEvent& event) noexcept {
            ++(event.talking ? started : ended);
        });
    REQUIRE(callback);
    rig.voice->SetTalkCallback(Move(callback.Value()));
    REQUIRE(rig.Submit(Friend, 0, 1));
    (void)rig.Frames(2);
    REQUIRE(started == 1);
    REQUIRE(ended == 0);
    rig.voice->ForgetTalker(Friend);
    (void)rig.Frame();
    CHECK(ended == 1);
    CHECK(rig.voice->TalkerCount() == 0);
}

TEST(EngineVoiceChat_MutedTalkerIsNotHeard) {
    Rig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.voice->SetTalkerMuted(Friend, true));
    CHECK(rig.Speak(Friend, 0, 8, 1) == 0.0f);
    CHECK(rig.voice->Stats().muted == 8);
    CHECK(rig.voice->TalkerCount() == 0);
    REQUIRE(rig.voice->SetTalkerMuted(Friend, false));
    REQUIRE(rig.voice->SetTalkerVolume(Friend, 0.5f));
    CHECK(math::IsNearlyEqual(rig.Speak(Friend, 20, 12, 2), InputLevel * 0.25f, 0.01f));

    // 오래 조용해 자리를 놓아도 음소거가 풀리지 않는다.
    REQUIRE(rig.voice->SetTalkerMuted(Friend, true));
    testNow += 61'000 * Millisecond;
    // 멈춤 페이드와 출력에 남은 소리를 흘려보낸다.
    (void)rig.Frames(10);
    REQUIRE(rig.Frames(5) == 0.0f);
    REQUIRE(rig.voice->TalkerCount() == 0);
    CHECK(rig.voice->IsTalkerMuted(Friend));
    CHECK(rig.Speak(Friend, 200, 8, 3) == 0.0f);

    rig.voice->ForgetTalker(Friend);
    CHECK(!rig.voice->IsTalkerMuted(Friend));
    CHECK(rig.voice->TalkerVolume(Friend) == 1.0f);
    CHECK(rig.voice->SetTalkerMuted(0, true).Error() == ErrorCode::InvalidArgument);
    CHECK(rig.voice->SetTalkerVolume(Friend, -1.0f).Error() == ErrorCode::InvalidArgument);
}

TEST(EngineVoiceChat_KeepsTheLongestQuietTalkerOut) {
    Rig rig;
    REQUIRE(rig.ready);
    // 자리를 다 채운다. 첫 사람이 가장 오래 조용하다.
    for (uint32 index = 0; index < MaxVoiceTalkers; ++index) {
        REQUIRE(rig.Submit(100 + index, 0, 0, true));
        testNow += Millisecond;
    }

    CHECK(rig.voice->TalkerCount() == MaxVoiceTalkers);
    // 32명까지만 동시에 푼다(voice.max_decoding 기본값).
    CHECK(rig.voice->Stats().refused == MaxVoiceTalkers - 32);
    testNow += 2'000 * Millisecond;
    REQUIRE(rig.Submit(Stranger, 0, 0));
    CHECK(rig.voice->TalkerCount() == MaxVoiceTalkers);
    CHECK(rig.voice->IsTalkerTalking(Stranger));
    CHECK(rig.voice->Stats().refused == MaxVoiceTalkers - 32);
}

TEST(EngineVoiceChat_RejectsBadPackets) {
    Rig rig;
    REQUIRE(rig.ready);
    const uint8 bytes[] = {0xff, 0, 0, 1};
    CHECK(rig.voice->SubmitPacket(Friend, Span<const uint8>(bytes), testNow).Error() ==
          ErrorCode::CorruptData);
    CHECK(rig.voice->SubmitPacket(0, Span<const uint8>(bytes), testNow).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.voice->Stats().malformed == 1);
    CHECK(rig.voice->TalkerCount() == 0);
}

TEST(EngineVoiceChat_LoopbackPlaysMyVoice) {
    Rig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.voice->StartVoice());
    REQUIRE(rig.voice->SetLoopback(true));
    rig.voice->SetTalking(true);
    CHECK(math::IsNearlyEqual(rig.Frames(40, InputLevel), InputLevel * 0.5f, 0.01f));
    CHECK(rig.voice->IsTalkerTalking(LoopbackVoiceTalker));
    StringBuilder<> text(rig.allocator);
    REQUIRE(rig.voice->Describe(text));
    CHECK(text.View().Find("input=Open", StringComparison::CaseSensitive) != IndexNone);
    CHECK(text.View().Find("recovered=", StringComparison::CaseSensitive) != IndexNone);
    REQUIRE(rig.voice->SetLoopback(false));
    CHECK(rig.voice->TalkerCount() == 0);
    // 따로 연 마이크는 닫지 않고, loopback이 연 마이크는 닫는다.
    CHECK(rig.voice->InputState() == VoiceInputState::Open);
    rig.voice->StopVoice();
    REQUIRE(rig.voice->SetLoopback(true));
    CHECK(rig.voice->InputState() == VoiceInputState::Open);
    REQUIRE(rig.voice->SetLoopback(false));
    CHECK(rig.voice->InputState() == VoiceInputState::Stopped);
}

TEST(EngineVoiceChat_ReopenedMicrophoneNeedsTheButtonAgain) {
    Rig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.voice->StartVoice());
    rig.voice->SetTalking(true);
    (void)rig.Frames(8, InputLevel);
    REQUIRE(rig.sent > 0);

    // 단추를 누른 채 장치를 잃는다. 닫힌 동안 단추를 놓는다.
    rig.host.LastBackend()->SignalLost();
    for (uint32 frame = 0; frame < 20 && rig.voice->InputState() == VoiceInputState::Open;
         ++frame) {
        (void)rig.Frame();
    }

    REQUIRE(rig.voice->InputState() == VoiceInputState::Lost);
    CHECK(rig.last.last);
    rig.voice->SetTalking(false);
    const uint32 sent = rig.sent;
    testNow += 2'000 * Millisecond;
    (void)rig.Frame();
    REQUIRE(rig.voice->InputState() == VoiceInputState::Open);
    (void)rig.Frames(10, InputLevel);
    CHECK(rig.sent == sent);

    rig.voice->SetTalking(true);
    (void)rig.Frames(8, InputLevel);
    CHECK(rig.sent > sent);
}

TEST(EngineVoiceChat_AsksAgainWhenThePermissionPromptIsNotShown) {
    Rig rig(audio::AudioCapturePermission::NotDetermined);
    REQUIRE(rig.ready);
    REQUIRE(rig.voice->StartVoice());
    REQUIRE(rig.permission.Requests() == 1);
    // 창이 뜨기 전에 액티비티가 멈춰 요청이 거두어진다.
    for (uint32 request = 2; request <= 3; ++request) {
        rig.permission.SetState(audio::AudioCapturePermission::NotDetermined);
        (void)rig.Frame();
        testNow += 2'000 * Millisecond;
        (void)rig.Frame();
        CHECK(rig.permission.Requests() == request);
        CHECK(rig.voice->InputState() == VoiceInputState::WaitingForPermission);
    }

    rig.permission.SetState(audio::AudioCapturePermission::NotDetermined);
    testNow += 2'000 * Millisecond;
    (void)rig.Frame();
    CHECK(rig.permission.Requests() == 3);
    CHECK(rig.voice->InputState() == VoiceInputState::Stopped);
}

TEST(EngineVoiceChat_RefusedTalkStaysRefusedUntilItEnds) {
    Rig rig;
    REQUIRE(rig.ready);
    // 64명이 한꺼번에 말한다. 늦게 온 32명은 풀지 않지만 자리를 지킨다.
    uint16 frame = 0;
    for (; frame < 5; ++frame) {
        for (uint32 index = 0; index < MaxVoiceTalkers; ++index) {
            REQUIRE(rig.Submit(100 + index, frame, 0));
        }

        (void)rig.Frames(2);
    }

    CHECK(rig.voice->Stats().refused == 5 * 32);
    // 65번째는 아무도 밀어내지 못한다.
    REQUIRE(rig.Submit(Stranger, 0, 0));
    CHECK(rig.voice->Stats().refused == 5 * 32 + 1);
    CHECK(!rig.voice->IsTalkerTalking(Stranger));

    // 앞의 32명이 끝나 자리가 비어도, 거절한 말은 가운데부터 들리지 않는다.
    for (uint32 index = 0; index < 32; ++index) {
        REQUIRE(rig.Submit(100 + index, frame, 0, true));
    }

    const VoiceTalkerId refused = 100 + 40;
    for (uint32 step = 0; step < 50; ++step, ++frame) {
        REQUIRE(rig.Submit(refused, frame, 0));
        (void)rig.Frames(2);
    }

    CHECK(!rig.voice->IsTalkerTalking(refused));
    REQUIRE(rig.Submit(refused, frame, 0, true));
    REQUIRE(rig.Submit(refused, static_cast<uint16>(frame + 1), 1));
    CHECK(rig.voice->IsTalkerTalking(refused));
}

TEST(EngineVoiceChat_LimitHoldsAfterAGameThreadHitch) {
    Rig rig;
    REQUIRE(rig.ready);
    // 400 ms 밀린 뒤에 꺼낸 묶음은 도착한 지 오래되었다.
    const uint64 arrival = testNow;
    testNow += 400 * Millisecond;
    for (uint32 index = 0; index < 40; ++index) {
        REQUIRE(rig.Submit(100 + index, 0, 0, false, InputLevel, arrival));
    }

    CHECK(rig.voice->Stats().refused == 8);
}

} // namespace voice_chat_subsystem_tests_file
