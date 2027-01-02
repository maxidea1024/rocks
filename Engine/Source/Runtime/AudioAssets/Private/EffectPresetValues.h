#pragma once

#include <Audio/AudioEffect.h>
#include <AudioAssets/BusEffectTypes.h>
#include <AudioAssets/SoundEffectPreset.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>

// 버스 효과 프리셋과 소리 효과 프리셋이 함께 쓰는 값
// 변환이다(Docs/Design/AudioSystem 3.47.6·3.72.3절).
namespace rocks::audio_assets_detail {

// 열거 값이 범위 안인지다(직렬화로 들어온 값 방어).
template <class Enum>
bool IsEnumWithin(Enum value, Enum last) noexcept {
    return static_cast<uint32>(value) <= static_cast<uint32>(last);
}

audio::DynamicsMode ToDynamicsMode(BusDynamicsType type) noexcept;
audio::EnvelopePeakMode ToPeakMode(BusDynamicsPeakMode mode) noexcept;

// bands를 EQ 값으로 바꾼다(종류도 정한다). audio::MaxEqBands보다 많으면 InvalidArgument다.
Result<void> MakeEqParams(const Array<BusEqBand>& bands, audio::AudioEffectParams& out) noexcept;

// 소리 효과 값에 프리셋(owner)의 키를 적고 값 범위를 본다.
Result<void> FinishSoundEffect(SoundEffectValue& out, const SoundEffectPreset& owner) noexcept;

} // namespace rocks::audio_assets_detail
