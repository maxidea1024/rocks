#pragma once

#include <Audio/AudioEffect.h>
#include <Audio/AudioMixerTypes.h>
#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

// 소리마다 거는 효과의 재생 값이다(Docs/Design/AudioSystem 3.72.3절). 게임 스레드가 에셋에서 만들고
// 제어 pipe가 읽는다(에셋 객체는 읽지 않는다).
namespace rocks {

// 효과 하나의 값이다. presetKey는 값을 만든 프리셋이다(AudioObjectKey — 값을 갱신할 때 찾는다).
struct SoundEffectValue {
    uint64 presetKey = 0;
    audio::AudioEffectParams params;
};

// 체인 스냅숏이다(앞 count개가 차례로 걸린다). chainKey는 체인 에셋(코드로 만들었으면 0),
// bypassMask의 bit는 건너뛸 칸이다. serial은 값을 만든 때의 생성 번호다(NextMixBusSerial — 프리셋
// 값 갱신과 선후를 가린다, 0이면 재생을 낸 때로 본다).
struct SoundEffectChainValue {
    uint64 chainKey = 0;
    uint64 serial = 0;
    uint32 count = 0;
    SoundEffectValue entries[audio::MaxVoiceEffects];
    uint32 bypassMask = 0;
    // 소리가 끝난 뒤에도 메아리와 잔향을 마저 낸다.
    bool playTails = false;
};

using SoundEffectChainRef = SharedPtr<const SoundEffectChainValue>;

// 효과 값 하나의 검사다. 프리셋 키 0, 소리에 걸 수 없는 종류(Convolution), 범위 밖 값은
// InvalidArgument다.
ROCKS_AUDIOASSETS_API Result<void> ValidateSoundEffectValue(const SoundEffectValue& value) noexcept;

// 체인 검사다. MaxVoiceEffects보다 많으면 CapacityExceeded, 효과 값 오류는 그 오류다.
ROCKS_AUDIOASSETS_API Result<void>
ValidateSoundEffectChainValue(const SoundEffectChainValue& chain) noexcept;

} // namespace rocks
