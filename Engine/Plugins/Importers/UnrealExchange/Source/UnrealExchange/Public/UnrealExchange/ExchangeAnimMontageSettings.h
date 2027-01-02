#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 애니메이션 컴포지션 설정 번역 표다(Docs/Design/UnrealExchange 21.6절). UAnimMontage
// 덤프(settings)의 최상위 키마다 행 하나다. 경고 detail은 이 표의 행 번호다.
namespace rocks {

// 표의 행 수다(명세로 옮김 11, 코드가 봄 4, 버림 14, Rocks 필드 없음 3).
inline constexpr usize ExchangeAnimMontageSettingRowCount = 32;

// 코드가 번호로 가리키는 행이다. CompositeSections는 덤프에 없고(정본은 data.sections) 섹션 경고의
// detail로만 쓴다.
enum class ExchangeAnimMontageSettingRow : uint32 {
    Skeleton = 0,
    BlendIn = 1,
    BlendOut = 2,
    BlendOutTriggerTime = 3,
    EnableAutoBlendOut = 4,
    RateScale = 5,
    TimeStretchCurveName = 6,
    BlendModeIn = 7,
    BlendModeOut = 8,
    BlendProfileIn = 9,
    BlendProfileOut = 10,
    CompositeSections = 11,
    TimeStretchCurve = 12,
    SyncSlotIndex = 15,
    SyncGroup = 26,
    ParentAsset = 30,
    AssetMappingTable = 31
};

ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeAnimMontageSettingRows() noexcept;

} // namespace rocks
