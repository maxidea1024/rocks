#pragma once

#include <AudioAssets/AttenuationTypes.h>
#include <AudioAssets/BusEffectTypes.h>
#include <AudioAssets/MixBusData.h>
#include <AudioAssets/ReverbPreset.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

// 리버브 존 값이다(Docs/Design/AudioSystem 3.48.5절 AU7h2, UE AAudioVolume·FInteriorSettings·
// FAudioVolumeSubmixOverrideSettings). ReverbZoneComponent가 만들어 AudioWorldSubsystem에 등록하고
// 제어 쪽이 공유 참조로 읽는다.
namespace rocks {

// 영역 안팎 설정이다(UE FInteriorSettings — 볼륨 선형, LPF Hz, 시간 s). exterior는 리스너가 안일 때
// 바깥 소리, interior는 리스너가 밖일 때 안쪽 소리에 쓴다(AU7h2b).
ROCKS_STRUCT()
struct ZoneInteriorSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 1,
                   Help = "Volume of sounds outside the zone heard from inside.")
    float exteriorVolume = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   Help = "Time to fade to the exterior volume.")
    float exteriorTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 20000, Units = "Hertz",
                   DisplayName = "Exterior LPF",
                   Help = "Low pass cutoff for sounds outside the zone heard from inside.")
    float exteriorLowPassFrequency = MaxAttenuationFilterFrequency;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   DisplayName = "Exterior LPFTime",
                   Help = "Time to fade to the exterior low pass cutoff.")
    float exteriorLowPassTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 1,
                   Help = "Volume of sounds inside the zone heard from outside.")
    float interiorVolume = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   Help = "Time to fade to the interior volume.")
    float interiorTime = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Max = 20000, Units = "Hertz",
                   DisplayName = "Interior LPF",
                   Help = "Low pass cutoff for sounds inside the zone heard from outside.")
    float interiorLowPassFrequency = MaxAttenuationFilterFrequency;
    ROCKS_PROPERTY(Edit, Category = "Interior Settings", Min = 0, Units = "Seconds",
                   DisplayName = "Interior LPFTime",
                   Help = "Time to fade to the interior low pass cutoff.")
    float interiorLowPassTime = 0.5f;
};

// 영역 안에서 버스 효과 체인을 바꾼다(UE FAudioVolumeSubmixOverrideSettings — chain이 비면 건너뜀).
struct ZoneBusOverrideValue {
    MixBusRef bus;
    BusEffectChainRef chain;
    float crossfadeSeconds = 0.0f;
};

// 영역 안 재생에 더하는 버스 send다(UE FAudioVolumeSubmixSendSettings — listenerInside면 리스너가
// 같은 영역에 있을 때, 아니면 리스너가 다른 곳에 있을 때 쓴다, 3.48.5절 AU7h2b).
struct ZoneBusSendValue {
    bool listenerInside = true;
    MixBusSendValue send;
};

inline constexpr uint32 MaxZoneBusOverrides = 8;
inline constexpr uint32 MaxZoneBusSends = 8;
// 장치에 등록할 수 있는 영역 수다(3.48.5절 — 게임 쪽에서 판정).
inline constexpr uint32 MaxReverbZones = 256;
// 리스너가 지금 영역을 떠나는 거리(cm — 경계 hysteresis, Rocks)다.
inline constexpr double ReverbZoneExitHysteresis = 10.0;

// 영역 값 스냅숏이다. priority가 높은 영역이 겹친 곳을 차지한다(동률은 먼저 등록한 것). reverb는
// UE FReverbSettings(applyReverb 거짓이면 World 기본 리버브, preset이 없으면 리버브 없음)다.
struct ReverbZoneValue {
    float priority = 0.0f;
    bool applyReverb = true;
    Optional<ReverbPresetValue> preset;
    float reverbVolume = 0.5f;
    float reverbFadeSeconds = 2.0f;
    ZoneInteriorSettings interior;
    uint32 overrideCount = 0;
    ZoneBusOverrideValue overrides[MaxZoneBusOverrides];
    uint32 sendCount = 0;
    ZoneBusSendValue sends[MaxZoneBusSends];
};

using ReverbZoneRef = SharedPtr<const ReverbZoneValue>;

// 검사다(InvalidArgument): 비유한 priority, 리버브 설정 검사 실패, 안팎 범위(볼륨 [0, 1], LPF
// [0, 20000], 시간 ≥ 0) 밖, override 수 초과·버스 사슬·체인 값 검사 실패.
ROCKS_ENGINEAUDIO_API Result<void>
ValidateZoneInteriorSettings(const ZoneInteriorSettings& settings) noexcept;
ROCKS_ENGINEAUDIO_API Result<void> ValidateReverbZoneValue(const ReverbZoneValue& value) noexcept;

// 두 값이 같은지다(버스·체인은 같은 공유 참조일 때만 — RefreshZone이 같은 값의 재등록을 건너뛴다).
ROCKS_ENGINEAUDIO_API bool SameReverbZoneValue(const ReverbZoneValue& a,
                                               const ReverbZoneValue& b) noexcept;

} // namespace rocks
