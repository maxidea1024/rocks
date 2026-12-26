#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/ShapeComponent.h>

namespace rocks {

// 상자 모양이다(UE UBoxComponent). extent는 반 크기(cm)다.
ROCKS_CLASS(DisplayName = "Box Collision", Category = "Collision")
class ROCKS_WORLD_API BoxComponent : public ShapeComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 반 크기(cm, UE BoxComponent.cpp:22)다.
    static constexpr double DefaultBoxHalfExtent = 32.0;

    explicit BoxComponent(Allocator& allocator) noexcept : ShapeComponent(allocator) {
    }

    RenderVisualizerKind VisualizerKind() const noexcept override {
        return RenderVisualizerKind::Box;
    }

    const Vec3d& UnscaledBoxExtent() const noexcept {
        return boxExtent_;
    }

    // Sparks 계산 속성 BoxExtent의 읽기 쪽이다(축마다 반 크기 cm, scale 전). C++ 코드는 복사하지
    // 않는 UnscaledBoxExtent를 쓴다.
    ROCKS_FUNCTION(Pure, ScriptGetter = "BoxExtent") Vec3d BoxExtentValue() const noexcept {
        return boxExtent_;
    }

    // extent × 월드 scale(성분별, 부호 유지 — UE GetScaledBoxExtent)이다.
    Vec3d ScaledBoxExtent() const noexcept;

    // 오류: 비유한·음수 성분(UE는 검증하지 않는다 — 음수는 상자가 뒤집힌다).
    ROCKS_FUNCTION(ScriptSetter = "BoxExtent")
    Result<void> SetBoxExtent(const Vec3d& extent) noexcept;

    // 반 크기 |extent × scale|의 회전 상자다(28.3절).
    Result<VolumeShape> TryWorldVolumeShape() const noexcept override;

    // 반폭 ScaledBoxExtent 상자를 부풀린 형상이다(UE UBoxComponent::GetCollisionShape).
    CollisionShape GetCollisionShape(double inflation) const noexcept override;

    // 반폭 boxExtent의 상자다(Docs/Design/PhysicsModule 2.4절 — scale은 Physics가 굽는다).
    Result<void> BuildBodyGeometry(BodyGeometry& geometry) const noexcept override;

    // UE UBoxComponent::IsZeroExtent.
    bool IsZeroExtent() const noexcept override;

protected:
    // 지역 (0, E, |E|)다(UE BoxComponent.cpp:122).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

private:
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 편집·경로 쓰기는 setter를 지나 효과를 미룬다. 실행 중 API는 SetBoxExtent다.
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnShapeSizeAssigned", Name = "boxExtent", Edit,
                   Category = "Shape", Min = 0, Units = "Centimeters",
                   Help = "Half extent of the box on each axis.")
    Vec3d boxExtent_ = Vec3d(DefaultBoxHalfExtent, DefaultBoxHalfExtent, DefaultBoxHalfExtent);
    ROCKS_SETTER(AssignBoxExtent, boxExtent_)
};

} // namespace rocks
