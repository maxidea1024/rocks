#pragma once

#include <AudioAssets/AttenuationTypes.h>
#include <AudioAssets/Modulation/ControlMixData.h>
#include <AudioAssets/Modulation/ControlModulatorData.h>
#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Result.h>
#include <EngineAudio/AudioListenerPlace.h>
#include <EngineAudio/AudioPlayback.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

// 도는 오디오 엔진을 들여다보는 값이다(Docs/Design/AudioSystem 3.61.3절). 월드
// 표시(audio.visualize)와 에디터의 Audio Inspector가 쓴다. AudioEngineSubsystem::BeginInspection이
// 켠다.
namespace rocks {

// 재생이 지금 무엇을 하는지다.
enum class PlaybackActivity : uint8 {
    // 시작을 기다린다(박자, 명령, 스트림의 첫 데이터).
    Waiting,
    Playing,
    // voice를 얻지 못했다.
    Voiceless,
    // 가상이다(가청 거리 밖이거나 동시 발음 그룹이 받지 않았다).
    Virtual,
    // 정지 요청을 받아 fade 중이다.
    Stopping
};

// 감쇠의 모양과 크기다(SoundAttenuation의 값 그대로 — 월드 표시가 그린다).
struct AudioAttenuationArea {
    SoundAttenuationShape shape = SoundAttenuationShape::Sphere;
    // 성분의 뜻은 SoundAttenuationShape에 있다.
    Vec3 extents;
    float falloffDistance = 0.0f;
    float coneOffset = 0.0f;
    float coneSphereRadius = 0.0f;
    float coneSphereFalloffDistance = 0.0f;
};

// 재생 하나의 한 순간이다. 크기는 모두 선형이다.
struct AudioPlaybackSnapshot {
    PlaybackHandle handle;
    AssetId asset;
    AudioSceneId scene;
    // 이 엔진에서 몇 번째로 재생했는지다(1부터).
    uint64 order = 0;
    // 재생을 낸 컴포넌트다(PlayOptions::component — 없으면 null, 이미 파괴됐을 수 있다).
    ObjectHandle component;
    PlaybackActivity activity = PlaybackActivity::Waiting;
    bool paused = false;
    // 끄기나 다른 소리의 solo 때문에 나가지 않는다. 아래 값은 끄지 않았을 때와 같고 peak만 0이다.
    bool silenced = false;
    // 월드에 자리가 있는지다. 거짓이면 position·rotation·distance는 뜻이 없다.
    bool positioned = false;
    // 부착 emitter다(AudioComponent의 재생). 없으면 무효다.
    AudioEmitterId emitter;
    Vec3d position;
    Quatd rotation = Quatd::Identity();
    // 그 scene이 거리를 재는 자리(AudioListenerPlace)까지의 거리와 최대 가청 거리다(cm — 감쇠가
    // 없으면 maxDistance는 0).
    float distance = 0.0f;
    float maxDistance = 0.0f;
    // 거리로 감쇠하는지와 그 모양이다(거짓이면 area는 뜻이 없다).
    bool attenuated = false;
    AudioAttenuationArea area;
    // voice 배정에 쓰는 크기(3.41.1절)와 거기 든 배수들이다.
    float volume = 0.0f;
    float attenuation = 1.0f;
    float occlusionVolume = 1.0f;
    // 차폐가 건 저역 통과 주파수다(차폐되지 않으면 MaxAttenuationFilterFrequency). lowPassHz는
    // 이것과 거리, 모듈레이션, 재생 값을 모두 합친 결과다.
    float occlusionLowPassHz = MaxAttenuationFilterFrequency;
    // 마지막 차폐 질의의 답이다.
    bool occluded = false;
    float focusVolume = 1.0f;
    float concurrencyScale = 1.0f;
    float lowPassHz = 0.0f;
    float highPassHz = 0.0f;
    float pitch = 1.0f;
    float priority = 0.0f;
    bool alwaysPlay = false;
    // 앞 묶음 뒤로 voice가 낸 가장 큰 표본이다(필터·감쇠 뒤, 패닝 앞). voice가 없으면 0이다.
    float peak = 0.0f;
    // 분류와 기본 버스의 에셋이다(없으면 null — 버스가 null이면 Master로 나간다).
    AssetId category;
    AssetId bus;
    // pitch를 반영한 재생 시간과 가상이 된 뒤 지난 시간이다.
    double playedSeconds = 0.0;
    double virtualSeconds = 0.0;
};

// scene 하나의 듣는 자리다(리스너를 받은 scene만).
struct AudioListenerSnapshot {
    AudioSceneId scene;
    AudioListenerPlace place;
    // 듣는 자리가 든 리버브 영역이다(RegisterReverbZone의 id, 0은 없음).
    uint64 reverbZone = 0;
};

// 등록된 리버브 영역 하나다(ReverbZoneAt).
struct AudioReverbZoneSnapshot {
    uint64 id = 0;
    AudioSceneId scene;
    VolumeShape shape;
    float priority = 0.0f;
    // 이 영역의 리버브를 쓰는지다(거짓이면 안팎 볼륨과 버스 설정만 있다).
    bool applyReverb = true;
};

// 끝난 재생 하나다. serial은 1씩 커진다. 마지막으로 본 serial보다 큰 것이 새것이다.
struct AudioPlaybackEnd {
    uint64 serial = 0;
    uint64 order = 0;
    ObjectHandle component;
    PlaybackHandle handle;
    AssetId asset;
    AudioSceneId scene;
    PlaybackEndReason reason = PlaybackEndReason::None;
    uint64 mixFrame = audio::UnsetMixFrame;
};

// 도는 모듈레이터 하나와 그 값이다(ModulatorAt).
struct AudioModulatorSnapshot {
    uint64 key = 0;
    // 이름, 종류, 매개변수다. 첫 묶음이 돌아오기 전에는 null일 수 있다.
    ControlModulatorRef modulator;
    // 정규화 값이다.
    float value = 1.0f;
};

// 켠 컨트롤 믹스 하나다(ControlMixSnapshots). 전역 버스 값도 버스마다 하나씩 든다.
struct AudioControlMixSnapshot {
    struct Stage {
        ControlModulatorRef bus;
        // 지금 값과 목표다(정규화).
        float value = 1.0f;
        float target = 1.0f;
    };

    // 전역 버스 값(SetGlobalControlBusValue)이면 null이다.
    ControlMixRef mix;
    // 꺼지는 중이다(release).
    bool stopping = false;
    // 저절로 꺼질 때까지 남은 시간이다. 음수면 끌 때까지 켜져 있다.
    double remainingSeconds = -1.0;
    uint32 stageCount = 0;
    Stage stages[MaxControlMixStages];
};

// 남겨 두는 끝난 재생 수다(차면 오래된 절반을 버린다).
inline constexpr uint32 MaxPlaybackEnds = 512;

// 끄거나 solo로 고를 수 있는 소리 수다(각각).
inline constexpr uint32 MaxAuditionSounds = 64;

// 끈 소리와 solo로 고른 소리다. 게임 쪽이 고치고 바뀐 묶음에 통째로 넘긴다.
class ROCKS_ENGINEAUDIO_API SoundAudition {
public:
    bool IsMuted(AssetId sound) const noexcept;
    bool IsSolo(AssetId sound) const noexcept;
    bool IsEmpty() const noexcept {
        return muted_.count == 0 && solo_.count == 0;
    }

    // 이 소리를 내지 않는지다: 껐거나, solo로 고른 소리가 있는데 이것이 아니다.
    bool Silences(AssetId sound) const noexcept;
    // 값이 바뀌었으면 참이다. 오류: null 에셋 InvalidArgument, MaxAuditionSounds를 넘으면
    // CapacityExceeded.
    Result<bool> SetMuted(AssetId sound, bool muted) noexcept;
    Result<bool> SetSolo(AssetId sound, bool solo) noexcept;
    void Clear() noexcept;

private:
    struct List {
        uint32 count = 0;
        AssetId sounds[MaxAuditionSounds];
    };

    static bool Contains(const List& list, AssetId sound) noexcept;
    static Result<bool> Set(List& list, AssetId sound, bool value) noexcept;

    List muted_;
    List solo_;
};

} // namespace rocks
