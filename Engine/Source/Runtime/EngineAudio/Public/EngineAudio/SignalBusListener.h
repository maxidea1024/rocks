#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>

// 게임 스레드가 신호 버스나 최종 출력을 듣는다(Docs/Design/AudioSystem 3.60c.6·3.61.5절 — UE
// UAudioBusSubsystem::AddPatchOutputForAudioBus와 FPatchOutputStrongPtr). 분석기처럼 소리를
// 그리거나 재는 쪽이 쓴다.
namespace rocks {

namespace engine_audio_detail {

struct SignalBusListening;

} // namespace engine_audio_detail

// 버스 하나나 최종 출력을 듣는 손잡이다. AudioEngineSubsystem의 ListenSignalBus와 ListenOutput이
// 준다. 없애면 듣기를 그만둔다.
//
// 사용 예:
//   auto made = audio.ListenSignalBus(bus.Target(), 48000);
//   if (!made) { return made.Error(); }
//   listener_ = Move(made.Value());
//   (void)audio.SetSignalBusSend(playback, audio::AudioSignalStage::PostEffect, bus.Target(), 1);
//   ...                                                        // 프레임마다
//   const uint32 frames = listener_.Read(channels, 2, MaxFrames);
//
// 수명: 엔진보다 오래 살아도 된다. 그때는 남은 표본을 읽은 뒤 더 오지 않는다. 엔진에 준
// allocator보다는 먼저 없앤다. 옮길 수만 있고 한 스레드에서만 쓴다.
class ROCKS_ENGINEAUDIO_API SignalBusListener {
public:
    // 아무것도 듣지 않는다.
    SignalBusListener() noexcept;
    ~SignalBusListener() noexcept;

    SignalBusListener(SignalBusListener&& other) noexcept;
    SignalBusListener& operator=(SignalBusListener&& other) noexcept;
    SignalBusListener(const SignalBusListener&) = delete;
    SignalBusListener& operator=(const SignalBusListener&) = delete;

    // ListenSignalBus나 ListenOutput이 준 손잡이인지다.
    bool IsValid() const noexcept {
        return static_cast<bool>(listening_);
    }

    // 버스 칸이나 믹서 patch 칸이 없어 듣지 못했다(원인은 로그). 다시 하려면 새로 만든다.
    bool HasFailed() const noexcept;

    // 무효면 0이다.
    uint32 Channels() const noexcept;
    uint32 SampleRate() const noexcept;

    // 지금 읽을 수 있는 frame 수다.
    uint32 AvailableFrames() const noexcept;
    // 최대 frames를 꺼내 targets(targetChannels개 채널, 버스보다 많으면 남는 채널은 0)에 쓴다. 꺼낸
    // frame 수다.
    uint32 Read(float* const* targets, uint32 targetChannels, uint32 frames) noexcept;
    // 제때 읽지 않아 버린 블록 수다(누계). 늘었으면 그 사이의 소리가 끊겨 있다.
    uint64 DroppedBlocks() const noexcept;

private:
    friend class AudioEngineSubsystem;

    explicit SignalBusListener(
        SharedPtr<engine_audio_detail::SignalBusListening>&& listening) noexcept;
    void Close() noexcept;

    SharedPtr<engine_audio_detail::SignalBusListening> listening_;
};

} // namespace rocks
