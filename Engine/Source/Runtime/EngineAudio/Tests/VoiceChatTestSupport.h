#pragma once

#include "AudioEngineTestSupport.h"

#include <Audio/NullAudioCapture.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <EngineAudio/VoiceChatSubsystem.h>
#include <TestSupport/Test.h>
#include <VoiceChat/Tests/VoiceTestCodec.h>

// 음성 채팅의 엔진 시험 장비다(Docs/Design/AudioSystem 3.69.9·3.70.7절): 가짜 마이크 → 묶음 → 재생
// → Null 출력. 시각은 시험이 움직인다. 자리가 없는 목소리의 Direct 패닝은 양쪽 0.5다.
namespace rocks::voice_chat_test {

using namespace rocks::engine_audio_test;
using namespace rocks::voicechat;

inline constexpr uint64 Millisecond = 1'000'000;
inline constexpr float InputLevel = 0.5f;
inline constexpr VoiceTalkerId Friend = 7;
inline constexpr VoiceTalkerId Stranger = 8;

inline uint64 testNow = 0;
inline uint32 testResets = 0;
// 지금까지 만든 decoder 수다.
inline uint32 testDecoders = 0;

inline uint64 TestClock() noexcept {
    return testNow;
}

inline Result<UniquePtr<VoiceEncoder>> MakeTestEncoder(Allocator& allocator, uint32) noexcept {
    auto made = UniquePtr<testcodec::TestVoiceEncoder>::TryMake(allocator, testResets);
    return made ? Result<UniquePtr<VoiceEncoder>>::Success(
                      UniquePtr<VoiceEncoder>(Move(made.Value())))
                : Result<UniquePtr<VoiceEncoder>>::Failure(made.Error());
}

inline Result<UniquePtr<VoiceDecoder>> MakeTestDecoder(Allocator& allocator) noexcept {
    ++testDecoders;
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

} // namespace rocks::voice_chat_test
