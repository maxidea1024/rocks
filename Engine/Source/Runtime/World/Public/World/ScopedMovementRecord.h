#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <World/Physics/TeleportMode.h>

namespace rocks {

// 미루는 묶은 이동 갱신 범위 하나의 기록이다(Docs/Design/PhysicsModule 11.3.2절). SceneComponent가
// 깊이 순으로 갖고 스택의 ScopedMovementUpdate는 handle·깊이만 갖는다 — 컴포넌트가 스택 객체
// 주소를 갖지 않아 범위가 어떻게 끝나든 끝난 범위를 따라가지 않는다. 엔진 내부 값이다(게임 코드는
// ScopedMovementUpdate를 쓴다).
struct ScopedMovementRecord {
    // 범위 시작 월드 transform(위치·회전·scale 성분 — UE InitialTransform)이다. 범위 끝의
    // IsTransformDirty와 skeletal body별 질의 기준(11.3.3절)이 쓴다.
    Transform initialWorld;
    // 범위 안 이동 방식 중 큰 쪽이다(None < TeleportPhysics < ResetPhysics — UE SetHasTeleported).
    TeleportMode teleport = TeleportMode::None;
    // overlap 갱신이 미뤄졌거나 옮겼다(UE bHasMoved).
    bool moved = false;
    // 범위 시작 때 컴포넌트의 미룬 겹침·hit 목록 길이다(RevertMove가 이 범위 몫만 자른다).
    usize overlapMark = 0;
    usize hitMark = 0;
    // 컴포넌트가 범위를 열 때마다 늘리는 번호(1부터)다. 스택 범위가 기억해, 파괴가 기록을 비운 뒤
    // 같은 깊이에 열린 새 범위의 기록을 옛 범위가 건드리지 않는다(11.3.2절).
    uint64 serial = 0;
};

} // namespace rocks
