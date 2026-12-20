#pragma once

#include <Base/Types.h>

namespace rocks {

// 인스턴스 번호 알림 구독 하나의 이름표다(InstancedStaticMeshComponent::AddInstanceIndexListener가
// 돌려준다 — Docs/Design/EngineRuntime 43.5절). 0은 빈 값이다. 한 컴포넌트 안에서 다시 쓰지 않는다.
struct InstanceIndexListenerHandle {
    uint32 id = 0;

    bool IsNull() const noexcept {
        return id == 0;
    }

    friend bool operator==(InstanceIndexListenerHandle, InstanceIndexListenerHandle) = default;
};

} // namespace rocks
