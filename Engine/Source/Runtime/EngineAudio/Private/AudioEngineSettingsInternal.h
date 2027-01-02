#pragma once

#include "ControlBatch.h"

#include <Audio/AudioPlatformData.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Config/CVarCommand.h>
#include <Config/CVarGroup.h>
#include <Config/CVarHandle.h>
#include <Core/Diagnostics/LogCategory.h>
#include <EngineAudio/AudioVisualization.h>

// EngineAudio 안에서 같이 쓰는 CVar 핸들·상수·로그 범주다(3.35.10절).
namespace rocks {

// EngineAudio 로그 범주다. 제어 pipe에서는 쓰지 않는다(게임 스레드에서만).
inline constexpr LogCategory LogEngineAudio{"EngineAudio"};

// 실제 voice 상한의 기본값(UE MaxChannels 기본 32 — AudioSettings.h:93)과 설정 상한이다.
inline constexpr uint32 DefaultMaxActiveVoices = 32;
inline constexpr uint32 MaxActiveVoicesSetting = 512;

// 믹서 voice 표를 실제 voice 상한의 몇 배로 만들지다. 놓기 대기(ACK 전) voice가 새 재생을 막지
// 않게 하는 여유분이다(3.35.6절).
inline constexpr uint32 MixerVoiceHeadroomFactor = 2;

// sidecar 청크 캐시 상한(audio.stream.cachekb — 3.46.4절)의 기본값(UE Windows 64 MB)과 설정 상한(4
// GB), KB 환산, 스트림마다 둘 청크 수(지금 청크 + 다음 청크)다.
inline constexpr int32 DefaultStreamCacheKilobytes = 65536;
inline constexpr int32 MaxStreamCacheKilobytes = 4 * 1024 * 1024;
inline constexpr uint64 BytesPerKilobyte = 1024;
inline constexpr uint64 ChunksPerStream = 2;

// 청크 캐시 상한 byte다(3.46.4절 Boot 검사): 설정 KB가 재생마다 청크 둘(지금 + 다음, 쿠킹 목표
// AudioTargetChunkBytes)을 두지 못하면 그 최소값으로 올리고 raised를 참으로 둔다. 목표보다 큰
// 단위가 있는 청크는 이를 넘을 수 있지만 재생 얻기의 초과 할당이 흡수한다.
inline uint64 ChunkCacheLimitBytes(int32 kilobytes, uint32 maxStreams, bool& raised) noexcept {
    const uint64 requested = static_cast<uint64>(kilobytes < 0 ? 0 : kilobytes) * BytesPerKilobyte;
    const uint64 minimum =
        static_cast<uint64>(maxStreams) * ChunksPerStream * audio::AudioTargetChunkBytes;
    raised = requested < minimum;
    return raised ? minimum : requested;
}

// audio.mixer.samplerate의 범위(0 = 장치 기본)다.
inline constexpr uint32 MinMixerSampleRateSetting = 8000;
inline constexpr uint32 MaxMixerSampleRateSetting = 192000;

namespace engine_audio_detail {

extern cvar::CVar<float> MasterVolumeVar;
extern cvar::CVar<float> UnfocusedVolumeVar;
extern cvar::CVar<int32> InterruptOtherAppsVar;
extern cvar::BootCVar<int32> MixerBlockFramesVar;
extern cvar::BootCVar<int32> MixerBufferCountVar;
extern cvar::BootCVar<int32> MixerSampleRateVar;
ROCKS_ENGINEAUDIO_API extern cvar::BootCVar<int32> MaxVoicesVar;
extern cvar::BootCVar<int32> MixerMaxBusesVar;
extern cvar::BootCVar<int32> MixerMaxEffectsVar;
// 꼬리 길이(ms)의 기본값과 상한이다.
inline constexpr int32 DefaultVoiceMaxTailMs = 30000;
inline constexpr int32 MaxVoiceMaxTailMs = 600000;
inline constexpr uint64 TailMillisecondsPerSecond = 1000;
extern cvar::BootCVar<int32> MixerMaxVoiceEffectsVar;
extern cvar::BootCVar<int32> VoiceMaxTailMsVar;
extern cvar::CVar<int32> VoiceEffectsVar;
extern cvar::BootCVar<int32> ReverbQuadVar;
extern cvar::BootCVar<int32> OutputChannelsVar;
extern cvar::BootCVar<String> SpatializationPluginVar;
extern cvar::CVar<int32> DeviceStallMsVar;
ROCKS_ENGINEAUDIO_API extern cvar::CVar<float> VoicesScaleVar;
extern cvar::CVar<int32> VoicesCountVar;
ROCKS_ENGINEAUDIO_API extern cvar::CVarGroup AudioQualityGroup;
extern cvar::CVar<int32> DeviceRetryMsVar;
extern cvar::ConsoleCommand AudioDevicesCommand;
extern cvar::ConsoleCommand AudioDeviceCommand;
ROCKS_ENGINEAUDIO_API extern cvar::BootCVar<int32> StreamWideStreamsVar;
extern cvar::CVar<int32> ReverbMultichannelVar;
// 진단 콘솔 명령(3.49.5절 — AudioDiagnostics.cpp)이다.
extern cvar::ConsoleCommand AudioStatsCommand;
extern cvar::ConsoleCommand AudioBeatClocksCommand;
extern cvar::ConsoleCommand AudioModulationCommand;
extern cvar::ConsoleCommand AudioSaveMixProfileCommand;
extern cvar::ConsoleCommand AudioLoadMixProfileCommand;
extern cvar::ConsoleCommand AudioSignalBusesCommand;
extern cvar::ConsoleCommand AudioGraphsCommand;
extern cvar::ConsoleCommand AudioInputsCommand;
extern cvar::ConsoleCommand AudioPlaybacksCommand;
extern cvar::ConsoleCommand AudioPlaybackCommand;
extern cvar::ConsoleCommand AudioBusesCommand;
extern cvar::ConsoleCommand AudioCaptureCommand;
extern cvar::ConsoleCommand AudioStopCaptureCommand;
extern cvar::ConsoleCommand AudioMuteCommand;
extern cvar::ConsoleCommand AudioSoloCommand;
extern cvar::ConsoleCommand AudioClearMutesCommand;
// 위 진단 명령 전부다(서브시스템이 묶고 푼다).
Span<cvar::ConsoleCommand* const> AudioDiagnosticCommands() noexcept;
extern cvar::BootCVar<int32> StreamRingFramesVar;
extern cvar::BootCVar<int32> StreamMaxStreamsVar;
ROCKS_ENGINEAUDIO_API extern cvar::BootCVar<int32> StreamCacheKilobytesVar;
extern cvar::CVar<int32> StreamDefaultLoadingVar;
extern cvar::CVar<float> ConcurrencyMinDistanceDeltaVar;
extern cvar::CVar<int32> FocusInitializeOnFirstUpdateVar;
extern cvar::CVar<float> MusicVolumeVar;
extern cvar::CVar<float> EffectsVolumeVar;
extern cvar::CVar<float> DialogueVolumeVar;
extern cvar::CVar<float> InterfaceVolumeVar;
extern cvar::CVar<float> OcclusionCheckIntervalVar;
extern cvar::CVar<int32> OcclusionDisableVar;
extern cvar::CVar<int32> ModulationEnabledVar;
extern cvar::CVar<int32> ModulationForceClampVar;
extern cvar::CVar<int32> ConcurrencyIncludeVolumeModulationVar;
extern cvar::CVar<int32> OcclusionFilterScaleVar;
extern cvar::CVar<int32> SubtitlesEnabledVar;
extern cvar::CVar<int32> VirtualEnabledVar;
extern cvar::CVar<int32> VirtualAllowPlayWhenSilentVar;
extern cvar::CVar<float> VirtualUpdateMinVar;
extern cvar::CVar<float> VirtualUpdateMaxVar;
extern cvar::CVar<float> VirtualPerfDistanceVar;
extern cvar::CVar<float> VirtualForceUpdateDistanceVar;
extern cvar::CVar<float> VirtualMaxWorldDistanceVar;

// audio.virtual.updatemin·updatemax의 상한(초)이다.
inline constexpr float MaxVirtualUpdateSeconds = 60.0f;

// audio.virtual.* CVar 값을 묶음 값으로 모은다(설정 문맥이 있을 때만 부른다).
VirtualizationSettings VirtualizationFromSettings() noexcept;
// audio.visualize.* 값이다(3.61.4절 — 설정 문맥이 있을 때만 부른다).
AudioVisualizationSettings VisualizationFromSettings() noexcept;
// audio.graph.* 값이다(3.57.5·3.57.8절).
GraphSettings GraphFromSettings() noexcept;
inline constexpr float DefaultGraphBudgetPercent = 50.0f;
inline constexpr float MaxGraphBudgetPercent = 1000.0f;
inline constexpr uint32 DefaultGraphBudgetBlocks = 8;
inline constexpr uint32 MaxGraphBudgetBlocks = 1000;

} // namespace engine_audio_detail

} // namespace rocks
