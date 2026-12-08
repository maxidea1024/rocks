#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks::physics {

// Physics 모듈 로그 범주다(LoggingSystem — 문구는 영어).
// - LogPhysics: 장면 생성·step 용량 초과 같은 모듈 동작.
// - LogPhysicsJolt: Jolt Trace hook으로 들어온 라이브러리 메시지.
inline constexpr LogCategory LogPhysics{"Physics"};
inline constexpr LogCategory LogPhysicsJolt{"Physics.Jolt"};

// 진단 코드다(Docs/Design/PhysicsModule 7.1.6·7.1.17절).
// - ResponseSetCapacity: 장면의 응답 묶음 칸 수가 object 층 색인 bit(21)를 넘었다. 그 body는 만들지
//   않거나(CreateBody 실패) 필터를 바꾸지 않는다(Warning).
inline constexpr char DiagResponseSetCapacity[] = "ResponseSetCapacity";
// - NonFiniteBodyInput: body 힘·충격량·속도 입력에 비유한 값이 있어 무시했다(Warning — 7.1.17절,
//   Jolt에 NaN을 넣지 않는다).
inline constexpr char DiagNonFiniteBodyInput[] = "NonFiniteBodyInput";
// - BodyShapeRebuildFailed: body scale이 바뀌었지만 형상을 다시 만들지 못해(할당·Jolt 형상 실패)
//   이전 형상을 두었다(Warning — 7.1.21절).
inline constexpr char DiagBodyShapeRebuildFailed[] = "BodyShapeRebuildFailed";
// - InvalidBodyMaterial: 물리 재질 값이 범위 밖이다(비유한·음수 마찰·밀도, [0, 1] 밖 반발, [0.1, 1]
//   밖 질량 거듭제곱, 62 초과 표면 — body를 만들지 않거나 옛 재질을 둔다, Warning — 7.1.31절).
inline constexpr char DiagInvalidBodyMaterial[] = "InvalidBodyMaterial";
// - ConstraintLimitApproximated: constraint 한계를 Jolt가 아직 UE 모양으로 풀지 못해 가까운
// 모양으로
//   두었다(각 soft → hard, Limited 선형 축 둘 이상 → 축마다 상자, 한계 restitution → 0 — 종류마다
//   프로세스에서 한 번 Warning, PhysicsModule 8.4절 PH8e 전).
inline constexpr char DiagConstraintLimitApproximated[] = "ConstraintLimitApproximated";
// - ConstraintsLeftAtShutdown: 장면을 지울 때 소유자가 지우지 않은 constraint가 남았다(Warning —
//   8.3절).
inline constexpr char DiagConstraintsLeftAtShutdown[] = "ConstraintsLeftAtShutdown";

} // namespace rocks::physics
