#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 스킨 메시 LOD 설정 에셋의 설정 번역 표다(Docs/Design/UnrealExchange 27.2절 2번).
// USkeletalMeshLODSettings 덤프(settings)의 최상위 키마다 행 하나이고, LOD(LODGroups)는 멤버 표로
// 재귀한다. 경고 detail은 이 표의 행 번호다(LOD 안의 경고는 LODGroups 행 번호).
namespace rocks {

// 표의 행 수다(옮김 2, Rocks 필드 없음 7).
inline constexpr usize ExchangeSkeletalMeshLodSettingRowCount = 9;

ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow>
ExchangeSkeletalMeshLodSettingRows() noexcept;

} // namespace rocks
