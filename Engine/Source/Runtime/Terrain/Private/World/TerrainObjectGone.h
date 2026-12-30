#pragma once

// 지형 색인 내부 판정이다(Docs/Design/Terrain 2.7절 TN2c1 — 등록과 World 질의가 같이 쓴다).
#include <Core/Error.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <World/World.h>

namespace rocks::terrain {

// object가 해제 hook 없이 사라졌는지다(World API 밖 파괴 — 회수됐거나 파괴 요청 상태). 조회가
// 다른 이유(Busy 등)로 실패하면 사라졌다고 보지 않는다(색인을 바꾸지 않는다).
inline bool IsObjectGone(World& world, ObjectHandle object) noexcept {
    auto lifecycle = world.Objects().InspectLifecycle(world.Access(), object);
    if (!lifecycle) {
        return lifecycle.Error() == ErrorCode::StaleHandle;
    }

    return lifecycle.Value() != ObjectLifecycle::Alive;
}

} // namespace rocks::terrain
