#pragma once

#include <Core/Guid.h>
#include <Object/AssetId.h>

namespace rocks {

// 굽기 장면 원소 하나가 속한 Level이다(Docs/Design/Ignis 9.6·14.8.4절). 게시가 결과를 Level마다
// LevelLightingData로 나눌 때 쓴다(굽기 키로는 어느 Level 몫인지 알 수 없다).
// - level: 그 Level 패키지의 에셋 id다(World::GetLevelAsset — 저장하지 않은 새 Level은 빈 값).
// - levelInstance: 레벨 인스턴스로 편입했으면 그 Guid, 단독 편입이면 빈 Guid다.
struct BakeTargetLevel {
    AssetId level;
    Guid levelInstance;

    friend constexpr bool operator==(const BakeTargetLevel&,
                                     const BakeTargetLevel&) noexcept = default;
};

} // namespace rocks
