#pragma once

#include <Base/Types.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>
#include <EngineAudio/AudioInspection.h>

// 재생을 월드에 그리는 설정과 색이다(Docs/Design/AudioSystem 3.61.4절 AU8b2 — UE au.3dVisualize.*).
// 그리기는 AudioWorldSubsystem이 프레임마다 한다. 켜는 길은 콘솔의 audio.visualize다.
namespace rocks {

class StringBuilderBase;

// 재생의 색이 말하는 것이다(audio.visualize.mode — UE au.3dVisualize.ActiveSounds).
enum class AudioVisualizationMode : uint8 {
    Off,
    // 크기: 0은 빨강, 1은 초록이다.
    Volume,
    // 크기: -30 dB 아래는 빨강, 0 dB는 초록이다.
    VolumeDecibels,
    // 듣는 자리까지의 거리: 가까우면 초록, 최대 가청 거리면 빨강이다.
    Distance,
    // 재생마다 다른 색이다.
    PerPlayback,
    // 차폐됐으면 빨강, 아니면 초록이다.
    Occlusion
};

// 그릴 재생이다(audio.visualize.source — UE au.3dVisualize.ActiveSounds.Type).
enum class AudioVisualizationSource : uint8 {
    All,
    // emitter에 붙은 재생(AudioComponent)만이다.
    Components,
    // 그 밖(PlayAt)만이다.
    Others
};

struct AudioVisualizationSettings {
    bool enabled = false;
    AudioVisualizationMode mode = AudioVisualizationMode::Volume;
    AudioVisualizationSource source = AudioVisualizationSource::All;
    bool virtualPlaybacks = true;
    bool listeners = false;
    bool attenuation = false;
    bool reverbZones = false;
};

// 재생의 색이다(mode가 Off면 흰색). 끈 소리는 늘 회색이다.
ROCKS_ENGINEAUDIO_API Color AudioVisualizationColor(AudioVisualizationMode mode,
                                                    const AudioPlaybackSnapshot& playback) noexcept;

// 재생 자리에 띄우는 글을 out 뒤에 붙인다(3.61.8절 — UE FAudioDebugger::DrawDebugInfo의 글). 이름과
// mode의 값이고, 가상 재생이면 mode와 무관하게 가상인 시간이다. name은 에셋 경로의 마지막 마디이고,
// 비면(메모리에서 만든 소리) "#순번"이다. 실패는 out의 Status에 남는다. FixedStringBuilder면
// 자리가 모자랄 때 뒤가 잘린다.
//
// 사용 예:
//   StringBuilder<128> text(allocator);
//   AppendAudioVisualizationText(AudioVisualizationMode::Volume, playback, "Footstep", text);
//   // "Footstep (Vol: 0.250 [Played: 1.20s])"
ROCKS_ENGINEAUDIO_API void AppendAudioVisualizationText(AudioVisualizationMode mode,
                                                        const AudioPlaybackSnapshot& playback,
                                                        StringView name,
                                                        StringBuilderBase& out) noexcept;

} // namespace rocks
