#pragma once

#include <Localization/Text.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <SoundGraph/SoundGraphTypes.h>

namespace rocks::editor {

// 핀 툴팁의 글이다(Docs/Design/AudioSystem 3.60b.5절).

// 이보다 작은 Audio는 "Silent"다.
inline constexpr float SoundPinSilenceDecibels = -96.0f;

// 핀 타입의 표시 이름이다("Float", "Clip Array").
Text SoundPinTypeText(soundgraph::SoundPinType type) noexcept;

// 핀 값 하나의 글이다. assetName은 Clip과 WaveTable bank의 이름이다(비면 "None"). 보일 값이 없는
// 타입(WaveTable)이나 hasValue가 거짓이면 빈 Text다.
//
// 사용 예:
//   const Text line = SoundPinValueText(reading, player.NameOf(player.PinAsset(reading)));
Text SoundPinValueText(const soundgraph::SoundGraphProbeReading& reading,
                       const Text& assetName) noexcept;

} // namespace rocks::editor
