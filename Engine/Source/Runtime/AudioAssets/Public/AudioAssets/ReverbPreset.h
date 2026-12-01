#pragma once

#include <AssetRuntime/Package.h>
#include <Audio/AudioEffect.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

// 리버브 프리셋이다(Docs/Design/AudioSystem 3.48.2절, UE UReverbEffect — 필드·기본값·범위). 장치
// 리버브(ActivateReverb·기본 리버브·AU7h2 리버브 존)가 쓴다. 값은 MakeValue 스냅숏으로 넘긴다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. 스냅숏은 값 타입이다.
namespace rocks {

// 리버브 종류다(convolution은 AU10 — 지금은 Unsupported).
ROCKS_ENUM()
enum class ReverbPresetKind : uint8 {
    Algorithmic,
    Convolution
};

// 프리셋 값 스냅숏이다(presetKey는 객체 키 — 전환이 같은 프리셋인지 가린다). params의 wet·dry·
// quad는 장치가 채운다.
struct ReverbPresetValue {
    uint64 presetKey = 0;
    audio::ReverbEffectParams params;
};

// UE UReverbEffect 기본값의 리버브 값이다(장치 리버브의 첫 값 — wet 0, 3.48.3절).
inline audio::ReverbEffectParams DefaultReverbPresetParams() noexcept {
    audio::ReverbEffectParams params;
    params.bypassEarlyReflections = true;
    params.reflectionsDelay = 0.007f;
    params.gainHf = 0.89f;
    params.reflectionsGain = 0.05f;
    params.bypassLateReflections = false;
    params.lateDelay = 0.011f;
    params.decayTime = 1.49f;
    params.density = 1.0f;
    params.diffusion = 1.0f;
    params.airAbsorptionGainHf = 0.994f;
    params.decayHfRatio = 0.83f;
    params.lateGain = 1.26f;
    params.gain = 0.32f;
    params.wetLevel = 0.0f;
    params.dryLevel = 0.0f;
    return params;
}

// 장치 기본 리버브 설정이다(UE FReverbSettings — apply 참, volume 0.5, fade 2 s). preset이 없거나
// apply가 거짓이면 리버브 없음(volume 0으로 전환)이다.
struct ReverbSettingsValue {
    bool apply = true;
    Optional<ReverbPresetValue> preset;
    float volume = 0.5f;
    float fadeSeconds = 2.0f;
};

ROCKS_CLASS()
class ROCKS_AUDIOASSETS_API ReverbPreset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ReverbPreset(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY() ReverbPresetKind kind = ReverbPresetKind::Algorithmic;
    // early reflection(UE 기본은 bypass 참)이다. 지연 s, gainHf·gain은 선형이다.
    ROCKS_PROPERTY() bool bypassEarlyReflections = true;
    ROCKS_PROPERTY() float reflectionsDelay = 0.007f;
    ROCKS_PROPERTY() float gainHf = 0.89f;
    ROCKS_PROPERTY() float reflectionsGain = 0.05f;
    // late reflection이다. 지연·감쇠 시간은 s다.
    ROCKS_PROPERTY() bool bypassLateReflections = false;
    ROCKS_PROPERTY() float lateDelay = 0.011f;
    ROCKS_PROPERTY() float decayTime = 1.49f;
    ROCKS_PROPERTY() float density = 1.0f;
    ROCKS_PROPERTY() float diffusion = 1.0f;
    ROCKS_PROPERTY() float airAbsorptionGainHf = 0.994f;
    ROCKS_PROPERTY() float decayHfRatio = 0.83f;
    ROCKS_PROPERTY() float lateGain = 1.26f;
    // 전체 gain이다(UE Gain 0.32 — 장치 변환에서 late gain으로 간다, 3.47.5절).
    ROCKS_PROPERTY() float gain = 0.32f;

    // 값 스냅숏이다. 오류: 범위 밖 InvalidArgument(UE는 자른다 — 07장), Convolution Unsupported.
    Result<void> MakeValue(ReverbPresetValue& out) const noexcept;
};

// 프리셋 값 검사다(presetKey 0·예약 키, 리버브 값 검사 실패는 InvalidArgument).
ROCKS_AUDIOASSETS_API Result<void>
ValidateReverbPresetValue(const ReverbPresetValue& value) noexcept;

// 장치 리버브 설정 검사다(프리셋 검사, volume [0, 1], fade ≥ 0 유한 — 아니면 InvalidArgument).
ROCKS_AUDIOASSETS_API Result<void>
ValidateReverbSettingsValue(const ReverbSettingsValue& value) noexcept;

} // namespace rocks
