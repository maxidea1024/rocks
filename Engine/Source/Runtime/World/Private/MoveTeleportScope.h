#pragma once

#include <World/Physics/TeleportMode.h>

namespace rocks::detail {

// 이동 중 body 이동 방식이다(자손의 OnTransformUpdated도 같은 방식 — UE UpdateComponentToWorld가
// teleport를 자식에 넘긴다, PhysicsModule 7.1.10절). 이동은 World 게임 thread에서 하므로 thread
// 범위 값이다. MoveComponent와 묶은 이동 갱신의 끝 전파(11.3.5절)가 연다. 한계: 범위 안에서 자손의
// OnTransformUpdated가 MoveComponent가 아닌 setter로 관계없는 컴포넌트를 옮기면 그 body도 이
// 방식을 받는다(안쪽 MoveComponent는 범위를 저장·복원한다). teleport를 받는 SetRelativeTransform과
// Actor의 순간 이동은 겹침 통지까지 이 범위 안이다.
inline thread_local TeleportMode t_moveTeleport = TeleportMode::None;

class MoveTeleportScope {
public:
    explicit MoveTeleportScope(TeleportMode teleport) noexcept : previous_(t_moveTeleport) {
        t_moveTeleport = teleport;
    }

    ~MoveTeleportScope() {
        t_moveTeleport = previous_;
    }

    MoveTeleportScope(const MoveTeleportScope&) = delete;
    MoveTeleportScope& operator=(const MoveTeleportScope&) = delete;

private:
    TeleportMode previous_;
};

} // namespace rocks::detail
