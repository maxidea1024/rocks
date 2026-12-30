#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 자막에 쓰는 값이다(Docs/Design/AudioSystem 3.59.2절). SoundSource 필드와 재생 스냅숏
// (SoundSubtitles)이 함께 쓴다.
namespace rocks {

// 자막이 사라지는 때다(UE ESubtitleDurationType).
ROCKS_ENUM()
enum class SubtitleDurationMode : uint8 {
    // 소리가 끝날 때(기본)다.
    SoundDuration = 0,
    // duration이 지난 때다. 소리가 먼저 끝나도 남는다.
    FixedDuration = 1
};

// 자막 종류다(UE ESubtitleType). 종류마다 화면 자리와 우선순위 경쟁이 따로다.
ROCKS_ENUM()
enum class SubtitleType : uint8 {
    // 대사 자막이다.
    Subtitle = 0,
    // 소리 설명을 포함한 자막 방송이다.
    ClosedCaption = 1,
    // 화면 해설이다.
    AudioDescription = 2
};

inline constexpr uint32 SubtitleTypeCount = 3;

// 자막을 보이는 가장 짧은 시간과 기본 시간(초 — UE
// SubtitleMinDuration·SubtitleDefaultDuration)이다.
inline constexpr float MinSubtitleDuration = 0.05f;
inline constexpr float DefaultSubtitleDuration = 3.0f;
// 자막 우선순위 기본값이다(UE FSubtitleAssetData::Priority).
inline constexpr float DefaultSubtitlePriority = 1.0f;
// 사운드 하나가 가질 수 있는 자막 수다.
inline constexpr uint32 MaxSoundSubtitles = 64;

} // namespace rocks
