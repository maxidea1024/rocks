#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 천 설정 번역 테이블이다(Docs/Design/UnrealExchange 20.2절 2번). 스킨 메시 덤프
// settings.MeshClothingAssets[i].properties.ClothConfigs의 값 하위 객체 properties를 Rocks
// ClothConfig·ClothSharedConfig 리플렉션 JSON으로 옮긴다(Docs/Design/ClothSimulation 2.4·2.5절 —
// 칸 이름은 UE 이름에서 bool 접두 b만 뗀 것과 대소문자만 다르다). 이 테이블의 경고는 스킨 메시
// 변환이 MeshClothingAssets 행으로 옮겨 낸다.
namespace rocks {

// 테이블의 행 수다(UChaosClothConfig 옮김 59, Rocks에 없음 1 / UChaosClothSharedSimConfig 5).
inline constexpr usize ExchangeClothConfigRowCount = 60;
inline constexpr usize ExchangeClothSharedConfigRowCount = 5;

// 설정 하위 객체의 UE 클래스 경로다(덤프 class — 이 둘 밖의 설정은 UnsupportedSetting 뒤 버린다).
inline constexpr StringView ExchangeChaosClothConfigClass = "/Script/ChaosCloth.ChaosClothConfig";
inline constexpr StringView ExchangeChaosClothSharedConfigClass =
    "/Script/ChaosCloth.ChaosClothSharedSimConfig";

// UChaosClothConfig → ClothConfig.
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeClothConfigRows() noexcept;

// UChaosClothSharedSimConfig → ClothSharedConfig.
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeClothSharedConfigRows() noexcept;

} // namespace rocks
