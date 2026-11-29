#pragma once

#include <Meta/Annotations.h>
#include <World/Environment/SphereReflectionCaptureComponent.h>
#include <World/Actor.h>
#include <World/Environment/ReflectionCapture.h>

namespace rocks {

// 구 반사 캡처 Actor다(UE ASphereReflectionCapture — ReflectionCaptureComponent.cpp:282).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API SphereReflectionCapture : public ReflectionCapture {
    ROCKS_GENERATED_BODY()

public:
    explicit SphereReflectionCapture(Allocator& allocator) noexcept : ReflectionCapture(allocator) {
    }

    // 선언 root SphereReflectionCaptureComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle CaptureComponentHandle() const noexcept override {
        return captureComponent.Handle();
    }

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SphereReflectionCaptureComponent> captureComponent;
};

} // namespace rocks
