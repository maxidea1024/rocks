#pragma once

#include <Core/Math/BoxSphereBounds.h>
#include <World/Physics/WorldGravity.h>

namespace rocks {

// WorldSettings 필드 기본값이다(Docs/Design/WorldSettings 3.2절 표 — UE BaseGame.ini·생성자).
// WorldSettings 클래스 기본값과 유효 WorldSettings가 없을 때의 World 값이 함께 쓴다.
//
// KillZ(cm — UE -UE_OLD_HALF_WORLD_MAX1, EngineDefines.h:37–39)다.
inline constexpr double DefaultKillZ = -1048575.0;
// 게임 시계 배율 범위다(UE BaseGame.ini:200–201).
inline constexpr double DefaultMinGlobalTimeDilation = 0.0001;
inline constexpr double DefaultMaxGlobalTimeDilation = 20.0;
// 프레임 delta 자르기 범위(초 — UE BaseGame.ini:198–199)다.
inline constexpr double DefaultMinUndilatedFrameTime = 0.0005;
inline constexpr double DefaultMaxUndilatedFrameTime = 0.4;

// 월드 경계 반폭(cm — UE HALF_WORLD_MAX = UE_LARGE_HALF_WORLD_MAX, EngineDefines.h:41–57)이다.
inline constexpr double HalfWorldMax = 4398046511104.0;

// 경계 상자(origin ± boxExtent)가 어느 축에서든 ±HalfWorldMax를 넘는지다(Docs/Design/WorldSettings
// 3.4.4절 — UE CheckStillInWorld의 경계 판정). Actor·발사체·경로 이동 판정이 쓴다.
//
// 사용 예:
//   if (IsOutsideWorldBounds(scene.Bounds())) { ... }   // 월드 밖으로 나갔다
inline bool IsOutsideWorldBounds(const BoxSphereBounds<double>& bounds) noexcept {
    const Vector3<double> low = bounds.origin - bounds.boxExtent;
    const Vector3<double> high = bounds.origin + bounds.boxExtent;
    return low.x < -HalfWorldMax || high.x > HalfWorldMax || low.y < -HalfWorldMax ||
           high.y > HalfWorldMax || low.z < -HalfWorldMax || high.z > HalfWorldMax;
}

// World가 맡아 둔 유효 WorldSettings 값이다(Docs/Design/WorldSettings 3.4.2절 —
// World::SettingsValues). KillZ 판정·게임 시계·중력 소비자는 WorldSettings Actor를 빌리지 않고 이
// 값을 읽는다. World가 유효 WorldSettings가 바뀔 때·물리 장면 접점을 바꿀 때·BeginPlay·프레임
// 시작(편집 효과 flush 뒤, 시계 진행 전)·RefreshWorldSettingsValues에서 다시 읽는다. 프레임 도중
// 필드를 써도 다음 프레임 시작까지 그대로다.
//
// 값은 이미 고친 값이다: 비유한 값은 필드 기본값, 음수 시간 값은 0(Warning은 World가 낸다).
// 유효 WorldSettings가 없으면(Initialize 전·Shutdown 뒤) 기본값이다.
//
// 사용 예:
//   const WorldSettingsValues& values = world.SettingsValues();
//   if (values.enableWorldBoundsChecks && location.z < values.killZ) { ... }
struct WorldSettingsValues {
    // 계산한 중력 Z(cm/s²)다: overrideWorldGravity면 globalGravityZ, 아니면 프로젝트 기본(물리
    // 장면이 있으면 PhysicsScene::DefaultGravityZ, 없으면 DefaultGravityZ −980 — 3.4.3절).
    double gravityZ = DefaultGravityZ;
    // KillZ·월드 경계 판정을 하는지다(WorldSettings 필드 — CVar world.bounds.disableChecks와 함께
    // 보는 것은 판정 쪽이다, 3.4.4절).
    bool enableWorldBoundsChecks = true;
    // 이 높이(cm, World Z) 아래로 떨어진 Actor를 정리한다(3.4.4절). 늘 유한하다.
    double killZ = DefaultKillZ;
    // World::SetTimeDilation이 자르는 게임 시계 배율 범위다(3.4.5절). 유한하고 0 이상이다(min >
    // max도 그대로 둔다 — 자르기가 UE Clamp 규칙을 따른다).
    double minGlobalTimeDilation = DefaultMinGlobalTimeDilation;
    double maxGlobalTimeDilation = DefaultMaxGlobalTimeDilation;
    // 프레임 delta(배율 전, 초)를 자르는 범위다(3.4.5절). min은 유한하고 0 이상이다.
    double minUndilatedFrameTime = DefaultMinUndilatedFrameTime;
    // 0 이상이고 +∞는 자르지 않음이다.
    double maxUndilatedFrameTime = DefaultMaxUndilatedFrameTime;
    // 이 World가 AI 시스템을 쓰는지다(3.5절). 플레이 중인 게임·Tryout World에서는 유효
    // WorldSettings가 다른 것으로 바뀔 때만 다시 읽는다.
    bool enableAiSystem = true;
};

} // namespace rocks
