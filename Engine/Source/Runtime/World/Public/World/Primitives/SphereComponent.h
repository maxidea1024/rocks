#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/ShapeComponent.h>

namespace rocks {

// 구 모양이다(UE USphereComponent).
ROCKS_CLASS(DisplayName = "Sphere Collision", Category = "Collision")
class ROCKS_WORLD_API SphereComponent : public ShapeComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 반지름(cm, UE SphereComponent.cpp:19)과 색(:20)이다.
    static constexpr float DefaultSphereRadius = 32.0f;
    static constexpr Color DefaultSphereColor = Color(255, 0, 0, 255);

    explicit SphereComponent(Allocator& allocator) noexcept : ShapeComponent(allocator) {
        shapeColor_ = DefaultSphereColor;
    }

    RenderVisualizerKind VisualizerKind() const noexcept override {
        return RenderVisualizerKind::Sphere;
    }

    // 반지름(cm, scale 전)이다. Sparks에는 setter와 함께 계산 속성 SphereRadius로 보인다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "SphereRadius")
    float UnscaledSphereRadius() const noexcept {
        return sphereRadius_;
    }

    // 반지름 × 최소 축 scale(절댓값 — UE GetShapeScale·GetMinimumAxisScale)이다.
    float ScaledSphereRadius() const noexcept;

    // 오류: 음수·비유한.
    ROCKS_FUNCTION(ScriptSetter = "SphereRadius")
    Result<void> SetSphereRadius(float radius) noexcept;

    // 반지름 sphereRadius의 구다(Docs/Design/PhysicsModule 2.4절 — scale은 Physics가 굽는다).
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

    // UE USphereComponent::IsZeroExtent.
    bool IsZeroExtent() const noexcept override;

    // 반지름 ScaledSphereRadius의 구다(28.3절).
    Result<VolumeShape> TryWorldVolumeShape() const noexcept override;

    // 반경 ScaledSphereRadius 구를 부풀린 형상이다(UE USphereComponent::GetCollisionShape).
    CollisionShape GetCollisionShape(double inflation) const noexcept override;

protected:
    // 지역 (0, (R, R, R), R)다(UE SphereComponent.cpp:25).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 편집·경로 쓰기는 setter를 지나 효과를 미룬다. 실행 중 API는 SetSphereRadius다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnShapeSizeAssigned", Name = "sphereRadius", Edit,
                   Category = "Shape", Min = 0, Units = "Centimeters",
                   Help = "Radius of the sphere.")
    float sphereRadius_ = DefaultSphereRadius;
    ROCKS_SETTER(AssignSphereRadius, sphereRadius_)
};

} // namespace rocks
