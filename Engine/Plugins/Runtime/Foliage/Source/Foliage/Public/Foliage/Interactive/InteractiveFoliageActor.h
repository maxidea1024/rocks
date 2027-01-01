#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Foliage/Interactive/FoliageSpring.h>
#include <Foliage/Interactive/FoliageSpringSettings.h>
#include <Foliage/Interactive/InteractiveFoliageComponent.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Primitives/CapsuleComponent.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>

namespace rocks {

// 캐릭터가 지나가거나 맞으면 스프링처럼 휘는 식생 하나다(Docs/Design/Foliage 14장 — UE
// AInteractiveFoliageActor). 보통의 정적 메시 액터처럼 놓고 메시를 고른다. 메시 둘레의 캡슐이 Pawn,
// 물리로 움직이는 것, 탈것, 부서지는 것을 느낀다. 레벨의 볼륨과 다른 식생에는 반응하지 않는다.
//
// 휜 정도는 메시 컴포넌트의 custom primitive data 네 칸에 쓴다(customPrimitiveDataIndex부터): 월드
// 회전축 셋과 각도(바퀴 수, 0 이하). 머티리얼은 Vector Parameter에서 Use Custom Primitive Data를
// 켜고 RotateAboutAxis로 World Position Offset을 만든다. 그러지 않은 머티리얼은 움직이지 않는다.
//
// 액터마다 Tick이 있다(가만히 있으면 꺼진다). 길가의 수십 그루에 쓴다. 숲은 식생 타입으로 칠한다.
// 모습만 바꾸므로 복제하지 않고, 전용 서버에서는 아무 일도 하지 않는다.
//
// 사용 예(총알이 풀숲에 맞았다):
//   world.With<InteractiveFoliageActor>(hit.actor, [&](InteractiveFoliageActor& plant) noexcept {
//       return plant.ApplyDamageImpulse(bulletDirection, 20.0f);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Interactive Foliage Actor",
            SubobjectClass(staticMeshComponent = "::rocks::InteractiveFoliageComponent"))
class ROCKS_FOLIAGE_API InteractiveFoliageActor : public StaticMeshActor {
    ROCKS_GENERATED_BODY()

public:
    // 메시가 없을 때의 캡슐이다(cm).
    static constexpr float DefaultCapsuleRadius = 60.0f;
    static constexpr float DefaultCapsuleHalfHeight = 200.0f;

    explicit InteractiveFoliageActor(Allocator& allocator) noexcept;

    // 닿음을 느끼는 캡슐이다. 놓인 액터에는 늘 있다(파괴되면 null).
    ObjectHandle CapsuleHandle() const noexcept {
        return capsule.Handle();
    }

    // 맞은 것처럼 휜다(UE TakeDamage). direction은 때린 것이 날아간 방향(월드, 길이는 보지
    // 않음)이고 damage는 피해의 크기다. 엔진에 공통 피해 기능이 없어 게임이 부른다. 오류: 비유한
    // 값, 음수 damage InvalidArgument(그대로 둔다).
    ROCKS_FUNCTION()
    Result<void> ApplyDamageImpulse(const Vec3d& direction, float damage) noexcept;

    // 지금 휜 정도다. 머티리얼에 넘기는 값과 같다(FoliageSpring::Bend).
    Vec4 Bend() const noexcept {
        return spring_.Bend();
    }

    // 휘었거나 캡슐에 겹친 것이 있어 Tick하는 중인지다. 가만히 있는 식생은 거짓이다(시작한 뒤의 첫
    // Tick까지는 참이다).
    bool IsAwake() const noexcept {
        return isAwake_;
    }

    // 캡슐을 메시에 맞춘다. 메시를 읽는 중이면 그대로 둔다. InteractiveFoliageComponent가 부른다.
    void FitCapsule(const StaticMeshComponent& mesh) noexcept;

    // 선언 컴포넌트의 기본값을 정한다. 오류: 할당 실패.
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    Result<void> OnAwake() noexcept override;
    void OnStart() noexcept override;
    void OnTick(const TickContext& context) noexcept override;
    void OnBeginOverlap(ObjectHandle otherActor) noexcept override;

    ROCKS_PROPERTY(Subobject, AttachParent = "staticMeshComponent")
    ObjectRef<CapsuleComponent> capsule;

public:
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", FlattenStruct)
    FoliageSpringSettings springSettings;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0, Max = 32,
                   DisplayName = "Custom Primitive Data Index",
                   Help = "First of the four custom primitive data values that tell the material "
                          "how the foliage bends: the rotation axis and the angle in turns.")
    int32 customPrimitiveDataIndex = 0;

private:
    // 지금 닿아 있는 액터 하나다.
    struct Contact {
        ObjectHandle actor;
        // 처음 닿은 쪽이다(FoliageSpring::TouchDirection).
        Vec2d direction;
    };

    // 닿은 액터들이 미는 힘을 더하고 contacts_를 고친다. 캡슐과 겹친 것이 있으면 참이다.
    bool GatherTouches(Vec2d& force) noexcept;
    void WriteBend() noexcept;
    // Tick을 켜거나 끈다. 오류: World의 Tick 등록 실패.
    Result<void> SetAwake(bool awake) noexcept;

    ROCKS_NATIVE() Array<Contact> contacts_;
    ROCKS_NATIVE() FoliageSpring spring_;
    ROCKS_NATIVE() Vec4 writtenBend_;
    ROCKS_NATIVE() bool isAwake_ = true;
};

} // namespace rocks
