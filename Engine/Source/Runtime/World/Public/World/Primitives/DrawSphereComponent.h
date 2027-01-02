#pragma once

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <World/Primitives/SphereComponent.h>

namespace rocks {

// 범위를 보여 주기만 하는 구다(UE UDrawSphereComponent — Docs/Design/EngineRuntime 24.3.6절).
// SphereComponent와 같은 선을 그리지만 기본으로 충돌하지 않고 겹침 이벤트도 내지 않는다. 기본은
// 게임에서 숨는다. Actor가 코드로 붙이는 컴포넌트라 에디터의 더하기 목록에는 나오지 않는다.
//
// 사용 예:
//   auto range = world.AddComponent<DrawSphereComponent>(actor);
//   world.With<DrawSphereComponent>(range.Value(), [](DrawSphereComponent& value) noexcept {
//       (void)value.SetSphereRadius(500.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Draw Sphere", Category = "Utility", HiddenInPicker)
class ROCKS_WORLD_API DrawSphereComponent : public SphereComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile(UE DrawSphereComponent.cpp:12)이다.
    static constexpr const char* DrawSphereCollisionProfileName = "NoCollision";

    explicit DrawSphereComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(DrawSphereCollisionProfileName);
    }
};

} // namespace rocks
