#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

namespace rocks {

// Level 하나의 굽기 입력 지문이다(Docs/Design/Ignis 14.9.10절 "레벨"). 게시가 그 Level의
// LevelLightingData::levelFingerprint에 넣고, 최신인지 볼 때 저장된 값과 비교한다.
// - level: Level 패키지의 에셋 id다(저장하지 않은 Level은 빈 값 하나로 모인다).
// - fingerprint: 0이 아니다.
struct BakeLevelFingerprint {
    AssetId level;
    uint64 fingerprint = 0;

    friend constexpr bool operator==(const BakeLevelFingerprint&,
                                     const BakeLevelFingerprint&) noexcept = default;
};

} // namespace rocks
