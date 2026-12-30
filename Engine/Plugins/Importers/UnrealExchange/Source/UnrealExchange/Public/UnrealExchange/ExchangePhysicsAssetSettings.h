#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 물리 에셋 설정 번역 표다(Docs/Design/UnrealExchange 22.2절 2번). 경고·오류 detail은 최상위
// 표(ExchangePhysicsAssetSettingRows)의 행 번호다 — 하위 표의 경고도 그것이 든 최상위 행으로
// 모은다.
namespace rocks {

// 최상위 표의 행 수다(코드가 봄 3, 버림 9, Rocks 필드 없음 1).
inline constexpr usize ExchangePhysicsAssetSettingRowCount = 13;

// 코드가 보는 행의 번호다.
enum class ExchangePhysicsAssetSettingRow : uint32 {
    SkeletalBodySetups = 0,
    ConstraintSetup = 1,
    NotForDedicatedServer = 2
};

// UPhysicsAsset 덤프(settings)의 최상위 키다.
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangePhysicsAssetSettingRows() noexcept;

// USkeletalBodySetup 덤프의 키다(값은 모두 코드가 읽는다 — Rocks 필드가 없는 칸의 경고만 낸다).
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangePhysicsBodyRows() noexcept;

// body DefaultInstance(FBodyInstance) 덤프 → BodySettings다. 충돌 켬·채널·응답과 물리 재질
// override는 코드가 읽는다.
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeBodyInstanceRows() noexcept;

// UPhysicsConstraintTemplate 덤프와 그 DefaultInstance(FConstraintInstance), 프로필
// 값(FConstraintProfileProperties) 덤프의 키다(값은 모두 코드가 읽는다 — 경고만 낸다).
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangePhysicsConstraintRows() noexcept;
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeConstraintInstanceRows() noexcept;
ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeConstraintProfileRows() noexcept;

} // namespace rocks
