#pragma once

#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks {

// 반사 캡처 Actor의 기반이다(UE AReflectionCapture — Docs/Design/EngineRuntime 27.6절). root가 반사
// 캡처 컴포넌트(Static)다. 파생: Sphere·Box·PlaneReflectionCapture.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API ReflectionCapture : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ReflectionCapture(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 반사 캡처 컴포넌트다(UE AReflectionCapture::CaptureComponent). 파생이 선언 subobject 필드를
    // 돌려준다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있고 파괴되면 null). 기반은 null이다.
    virtual ObjectHandle CaptureComponentHandle() const noexcept {
        return ObjectHandle{};
    }
};

} // namespace rocks
