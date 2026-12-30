#pragma once

#include <Audio/AudioMixerTypes.h>
#include <AudioAssets/MixBusTypes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Curves/TangentCurve.h>
#include <Object/AssetId.h>

// 신호 버스 스냅숏이다(Docs/Design/AudioSystem 3.54.2절 AU10c2). 게임 스레드의 MakeRef·평탄화가
// 만들고 재생·엔진 API가 싣는다. 제어 쪽이 Registry 없이 읽는다.
namespace rocks {

inline constexpr uint32 MaxSignalBusNameBytes = 64;
// 재생 하나의 신호 send 수다(믹서 voice 상한과 같다 — 세 목록 합).
inline constexpr uint32 MaxSoundSignalBusSends = audio::MaxSignalBusSends;

// 신호 버스 하나를 가리킨다: 에셋 SignalBus면 그 객체 키·채널, 자동 버스면 SignalBusSound 키·그
// busChannels(3.54.2절 — 평탄화가 정하므로 같은 키의 채널은 원천마다 같다).
struct SignalBusTarget {
    uint64 key = 0;
    uint32 channels = 0;
    // 버스 에셋이다(진단이 이름을 찾는다. 실행 중에 만든 버스면 null).
    AssetId asset{};

    bool IsValid() const noexcept {
        return key != 0 && channels != 0;
    }
};

struct SignalBusData {
    SignalBusTarget bus;
    uint32 nameBytes = 0;
    char name[MaxSignalBusNameBytes] = {};

    StringView Name() const noexcept {
        return StringView(name, nameBytes);
    }
};

using SignalBusRef = SharedPtr<const SignalBusData>;

// 신호 send 하나의 값이다(UE FSoundSourceBusSendInfo — 대상 하나, 지점 하나).
struct SignalBusSendValue {
    SignalBusTarget bus;
    audio::AudioSignalStage stage = audio::AudioSignalStage::PostEffect;
    MixBusSendLevelMethod levelMethod = MixBusSendLevelMethod::Constant;
    float level = 1.0f;
    float minLevel = 0.0f;
    float maxLevel = 1.0f;
    float minDistance = DefaultMixBusSendMinDistance;
    float maxDistance = DefaultMixBusSendMaxDistance;
    SharedPtr<const TangentCurve> levelCurve;
    bool lowPassEnabled = false;
    float lowPassHz = MaxMixBusSendFilterHz;
    bool highPassEnabled = false;
    float highPassHz = MinMixBusSendFilterHz;
};

// 채널 수(1·2·4·6·8)인지다.
ROCKS_AUDIOASSETS_API bool IsSignalBusChannelCount(uint32 channels) noexcept;

// 값 검사다: 대상 무효·채널 밖, 지점·방법 범위 밖, 비유한·음수 level·거리, 필터 범위 밖, 곡선
// 방법인데 곡선 없음(InvalidArgument).
ROCKS_AUDIOASSETS_API Result<void>
ValidateSignalBusSendValue(const SignalBusSendValue& send) noexcept;

// 리스너 거리 distance(cm)에서의 send level이다(UE FMixerSource::UpdateBusSends —
// AudioMixerSource.cpp:1835–1853): Constant는 [0, 1], 거리 방법은 α = clamp((d − min) / max(max −
// min, 1), 0, 1)로 선형·곡선, [0, 1]로 자른다.
ROCKS_AUDIOASSETS_API float EvaluateSignalBusSendLevel(const SignalBusSendValue& send,
                                                       float distance) noexcept;

} // namespace rocks
