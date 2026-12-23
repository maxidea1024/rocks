#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeLimits.h>

namespace rocks {

// 기본 품질 수준이다(UE fx.Niagara.QualityLevel 기본값 3 — Epic).
inline constexpr int32 PlumeDefaultQualityLevel = 3;

// 시스템 인스턴스 하나가 한 프레임에 쓰는 엔진 값이다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.3절, UE FNiagaraGlobalParameters·FNiagaraSystemParameters·
// FNiagaraOwnerParameters). 묶음이 프레임 시작에 모으고, 엔진 값 공급(PlumeEngineValueBits)이
// 읽는다. 소유자 값은 tile 기준 상대 변환·이전 위치 차 속도·LWC
// tile이다(08.19-Pu5eSpaceAndBounds.ko.md 8.19.2절). 값이 아직 없는 단계(규모·고정 틱)는 UE
// 기본값으로 둔다.
// - 전역: worldDeltaTime·deltaTime·inverseDeltaTime(dt > 0일 때 1 / dt, 아니면 0)·time·realTime·
//   qualityLevel, 묶음 값 numSystemInstances(이 프레임 전부터 Running인 수 — 시스템 단계만).
// - Owner: 위치·크기·회전·축·행렬 여섯(PlumeSetEngineOwnerTransform이 tile 기준 상대 변환으로
//   채움), 속도·LWC tile(모으기가 채움), 요청 실행 상태.
// - System: 나이·tick 수(모은 뒤 묶음이 늘림), 입자 수 합·이미터 수·살아 있는 이미터 수·시드.
// - emitters: 이미터마다 값(인스턴스가 소유 — 이 Span은 그 배열을 가리킨다).
//
// 사용 예:
//   PlumeEngineFrame frame;
//   frame.deltaTime = dt;
//   frame.inverseDeltaTime = dt > 0.0f ? 1.0f / dt : 0.0f;
//   PlumeSetEngineOwnerTransform(frame, transform);
//
// 수명: emitters가 가리키는 배열은 이 프레임 값을 읽는 동안 살아 있어야 한다.
struct PlumeEngineFrame {
    float worldDeltaTime = 0.0f;
    float deltaTime = 0.0f;
    float inverseDeltaTime = 0.0f;
    float time = 0.0f;
    float realTime = 0.0f;
    int32 qualityLevel = PlumeDefaultQualityLevel;
    int32 numSystemInstances = 0;
    float globalSpawnCountScale = 1.0f;
    float globalSystemCountScale = 1.0f;

    Vec3 ownerPosition = Vec3::Zero();
    Vec3 ownerScale = Vec3::One();
    Quat ownerRotation = Quat::Identity();
    Vec3 ownerVelocity = Vec3::Zero();
    Vec4 ownerLwcTile = Vec4(0.0f, 0.0f, 0.0f, PlumeLwcTileSize);
    Mat4 ownerLocalToWorld = Mat4::Identity();
    Mat4 ownerWorldToLocal = Mat4::Identity();
    Mat4 ownerLocalToWorldNoScale = Mat4::Identity();
    Mat4 ownerWorldToLocalNoScale = Mat4::Identity();
    float ownerLodDistance = 0.0f;
    float ownerLodDistanceFraction = 0.0f;
    float ownerTimeSinceRendered = 0.0f;
    PlumeExecutionState ownerExecutionState = PlumeExecutionState::Active;

    float systemAge = 0.0f;
    int32 systemTickCount = 0;
    int32 systemNumParticles = 0;
    int32 systemNumEmitters = 0;
    int32 systemNumEmittersAlive = 0;
    int32 systemRandomSeed = 0;
    int32 systemSignificanceIndex = 0;
    int32 systemCurrentTimeStep = 0;
    int32 systemNumTimeSteps = 1;
    float systemTimeStepFraction = 1.0f;

    Span<const PlumeEngineEmitterFrame> emitters;
};

// transform(소유자 컴포넌트의 세계 변환)으로 frame의 Owner 변환 값을 채운다(UE
// TickInstanceParameters_Concurrent와 같은 식): 위치·크기·회전은 float로 줄이고, 축은 float 회전의
// X·Y·Z 축, LocalToWorld는 크기 포함 행렬(S·R·T — UE ToMatrixWithScale), NoScale은 크기 1 행렬,
// WorldToLocal은 double 역행렬을 float로 줄인 값이다. 역행렬을 만들 수 없으면(세 축이 거의 0이거나
// 행렬식 0) 항등 행렬이다(UE FMatrix::Inverse). LWC tile·속도는 바꾸지 않는다(모으기가 쓴다).
ROCKS_PLUME_API void PlumeSetEngineOwnerTransform(PlumeEngineFrame& frame,
                                                  const Transform& transform) noexcept;

// tile rebase로 frame(이전 프레임 사본)의 소유자 값을 옮긴다(UE UpdateLWCTile Rebase —
// 08.19-Pu5eSpaceAndBounds.ko.md 8.19.3절 2): LocalToWorld 두 벌 이동 행 += shift(float),
// WorldToLocal 두 벌 = 그 float 역행렬(세 축이 모두 거의 0이거나 역행렬이 없으면 항등 — UE
// FMatrix44f::Inverse), 위치 += shift, LWCTile = (newTile, PlumeLwcTileSize)(PUD146 3 — UE는 w가
// 1이 됨).
//   PlumeRebaseEngineOwnerFrame(previous, Vec3(shift), newTile);
ROCKS_PLUME_API void PlumeRebaseEngineOwnerFrame(PlumeEngineFrame& frame, const Vec3& shift,
                                                 const Vec3& newTile) noexcept;

} // namespace rocks
