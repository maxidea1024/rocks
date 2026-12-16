#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Matrix4.h>
#include <Cloth/ClothTeleportMode.h>
#include <Cloth/ClothTeleportOverride.h>
#include <Cloth/ClothTeleportThresholds.h>

// 천 teleport 판정이다(Docs/Design/ClothSimulation 13.3.4절 — UE
// ClothingSimulationTeleportHelpers). 컴포넌트가 문맥을 채울 때 루트 본 월드 행렬 둘로 teleport
// 모드를 고른다.
//
// 사용 예:
//   ClothTeleportThresholds thresholds;
//   thresholds.distanceSquared = ClothTeleportDistanceSquared(300.0f);
//   const ClothTeleportMode mode = ClothCalculateTeleport(ClothTeleportMode::None, rootNow,
//                                                         rootBefore, thresholds, cvars);
namespace rocks {

// 회전 문턱(도)의 cos이다: degrees > 0이면 cos(라디안 — float), 아니면 1(판정 끔 — UE
// ComputeTeleportCosineRotationThreshold).
ROCKS_CLOTH_API float ClothTeleportCosine(float degrees) noexcept;

// 거리 문턱(cm)의 제곱이다: distance > 0이면 distance², 아니면 0(판정 끔 — UE
// ComputeTeleportDistanceThresholdSquared).
ROCKS_CLOTH_API float ClothTeleportDistanceSquared(float distance) noexcept;

// teleport 모드를 고른다(UE CalculateClothingTeleport). mode가 None일 때만 판정한다: 두 행렬 원점
// 거리 제곱(double을 float로)이 문턱보다 크거나, current × previous⁻¹의 3×3 대각합 t로 (t − 1) /
// 2가 cos 문턱보다 작으면 resetAfterTeleport에 따라 TeleportAndReset·Teleport다. cvars.enabled면
// CVar 값을 쓴다(cos은 > 0 검사 없음 — UE 그대로). previous가 역행렬이 없으면 단위 행렬로 본다(UE
// InverseFast가 ensure 뒤 단위 행렬을 낸다).
//
// 인자:
// - current·previous: 루트 본(메시 본 0) 월드 행렬이다(scale 포함, 행 벡터 규약).
ROCKS_CLOTH_API ClothTeleportMode ClothCalculateTeleport(
    ClothTeleportMode mode, const Mat4d& current, const Mat4d& previous,
    const ClothTeleportThresholds& thresholds, const ClothTeleportOverride& cvars) noexcept;

} // namespace rocks
