#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 물리 재질 설정 번역 표다(Docs/Design/UnrealExchange 19.2절 2번). UPhysicalMaterial
// 덤프(settings)의 최상위 키마다 행 하나다. 경고·오류 detail은 이 표의 행 번호다.
namespace rocks {

// 표의 행 수다(옮김 10, 코드가 봄 1, Rocks 필드 없음 7, 버림 2).
inline constexpr usize ExchangePhysicalMaterialSettingRowCount = 20;

// 코드가 보는 행의 번호다.
enum class ExchangePhysicalMaterialSettingRow : uint32 {
    SurfaceType = 10
};

ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow>
ExchangePhysicalMaterialSettingRows() noexcept;

} // namespace rocks
