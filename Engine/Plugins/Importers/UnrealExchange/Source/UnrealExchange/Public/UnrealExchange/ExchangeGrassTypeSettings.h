#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 지형 grass 종류 설정 번역 테이블이다(Docs/Design/UnrealExchange 24.2절 2번). ULandscapeGrassType
// 덤프(settings)의 최상위 키마다 행 하나이고, variety의 멤버는 GrassVarieties 행의 멤버 테이블이다.
// 경고 detail은 최상위 행 번호다.
namespace rocks {

// 최상위 행의 번호다.
enum class ExchangeGrassTypeSettingRow : uint32 {
    GrassVarieties = 0,
    EnableDensityScaling = 1,
    StateHash = 2
};

inline constexpr usize ExchangeGrassTypeSettingRowCount = 3;

// usesQualityLevels(교환 data — UE UEngine::UseGrassVarityPerQualityLevels)가 참이면 밀도와 두
// 거리를 품질 수준별 필드에서, 거짓이면 플랫폼별 필드에서 읽는 테이블이다. 고르지 않은 쪽은 경고
// 없이 버린다(UE도 읽지 않는다).
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow>
ExchangeGrassTypeSettingRows(bool usesQualityLevels) noexcept;

} // namespace rocks
