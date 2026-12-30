#pragma once

#include <Base/Types.h>

namespace rocks {

// 시작한 camera shake 하나를 가리킨다(Docs/Design/EngineRuntime 37.8.5절 — UE는 인스턴스 포인터).
// CameraDirector 안 증가 번호이고 0이 null이다. shake가 끝나면 낡은 handle이 되어 정지·조회가
// 무시한다.
struct CameraShakeHandle {
    uint64 id = 0;

    bool IsNull() const noexcept {
        return id == 0;
    }

    friend bool operator==(CameraShakeHandle left, CameraShakeHandle right) noexcept {
        return left.id == right.id;
    }
};

} // namespace rocks
