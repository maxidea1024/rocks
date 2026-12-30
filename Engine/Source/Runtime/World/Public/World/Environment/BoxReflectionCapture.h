#pragma once

#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Environment/BoxReflectionCaptureComponent.h>
#include <World/Actor.h>
#include <World/Environment/ReflectionCapture.h>

namespace rocks {

// 상자 반사 캡처 Actor다(UE ABoxReflectionCapture). root 상대 scale (1000, 1000, 400)이 상자
// 크기다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_WORLD_API BoxReflectionCapture : public ReflectionCapture {
    ROCKS_GENERATED_BODY()

public:
    // 기본 상자 scale(UE ReflectionCaptureComponent.cpp:335)이다.
    static constexpr double DefaultScaleXY = 1000.0;
    static constexpr double DefaultScaleZ = 400.0;

    explicit BoxReflectionCapture(Allocator& allocator) noexcept : ReflectionCapture(allocator) {
    }

    // 선언 root BoxReflectionCaptureComponent다(Docs/Design/Prefab 10.7절 — SpawnActor부터 있다.
    // 파괴되면 null).
    ObjectHandle CaptureComponentHandle() const noexcept override {
        return captureComponent.Handle();
    }

    // 선언 root의 기본값을 정한다(Docs/Design/Prefab 10.2절 — SpawnActor·로드 instancing이 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<BoxReflectionCaptureComponent> captureComponent;
};

} // namespace rocks
