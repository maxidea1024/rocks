#pragma once

#include <Audio/AudioMixerTypes.h>
#include <Audio/AudioOutputRing.h>
#include <Core/Result.h>
#include <EngineAudio/AudioControlStats.h>
#include <EngineAudio/AudioPlayback.h>
#include <EngineAudio/AudioTraceTypes.h>
#include <Object/AssetId.h>

// 오디오 trace(Docs/Design/AudioSystem 3.49.2절 AU8a)다. 채널 audio·형 Audio.Playback은 EngineAudio
// 모듈 Startup이 실행 중인 세션에 등록하고, 카운터는 표준 counter 채널을 쓴다. 게임 스레드에서만
// 기록한다(제어·AudioRT는 trace를 쓰지 않는다).
namespace rocks {

// 재생 요청 하나를 기록한다(handle과 원본 에셋·scene을 잇는다 — 결과 기록만으로는 어떤 소리인지
// 알 수 없다).
void TraceAudioPlaybackRequested(PlaybackHandle handle, uint32 scene, const AssetId& asset,
                                 uint64 revision) noexcept;

// 재생 결과 하나를 기록한다(채널이 꺼져 있으면 분기 하나).
void TraceAudioPlaybackEvent(const PlaybackEvent& event) noexcept;

// 돌아온 묶음의 통계로 카운터를 설정한다.
void UpdateAudioTraceCounters(const AudioControlStats& stats,
                              const audio::AudioMixerCounters& mixer,
                              const audio::AudioOutputRingCounters& ring, uint32 deviceSwaps,
                              uint32 renderMaxPercent) noexcept;

} // namespace rocks
