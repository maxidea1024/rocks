#pragma once

#include <AssetRuntime/Package.h>
#include <Collision/BodyMaterial.h>
#include <Collision/CombineMode.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>

// 물리 재질 에셋이다(Docs/Design/PhysicsModule 7.1.31절 PH7a2, UE UPhysicalMaterial — 필드·기본값은
// PhysicalMaterial.cpp:42–60). 물리 장면은 에셋을 모르고 MakeBodyMaterial이 만든 값(BodyMaterial)만
// 받는다. 쓰는 곳: body override(BodySettings::physMaterialOverride), 메시 물리
// 재질(StaticMesh::physicalMaterial — UE BodySetup PhysMaterial), 머티리얼 물리 재질(PH7b).
//
// UE의 Strength·DamageModifier(Chaos 파괴)·SoftCollision·BaseFrictionImpulse(실험)·DebugColor와
// 효과가 없는 override 플래그 둘(bOverrideFrictionCombineMode·bOverrideRestitutionCombineMode —
// 5.8에서 읽는 곳이 없다)은 두지 않는다. 잠듦 문턱 셋은 값만 보존한다(Jolt는 장면 값 하나
// — 7.1.31절 한계).
//
// 사용 예(얼음 재질을 만들어 body 재질 값으로 바꾼다):
//   ice.friction = 0.05f;
//   ice.frictionCombineMode = CombineMode::Min;
//   BodyMaterial value;
//   if (ice.MakeBodyMaterial(value)) { /* value.source == ice.Id() */ }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. BodyMaterial은 값 타입이다.
namespace rocks {

// UE 잠듦 문턱 기본값이다(PhysicalMaterial.cpp:49–51 — 선속도 cm/s, 각속도 rad/s, 잠들기 전 연속
// 프레임 수).
inline constexpr float DefaultSleepLinearVelocityThreshold = 1.0f;
inline constexpr float DefaultSleepAngularVelocityThreshold = 0.05f;
inline constexpr int32 DefaultSleepCounterThreshold = 4;

ROCKS_CLASS()
class ROCKS_PHYSICSASSETS_API PhysicalMaterial final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PhysicalMaterial(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 마찰·정지 마찰 계수다(0 이상 — 정지 마찰은 Jolt가 쓰지 않는다, 값은 보존).
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0)
    float friction = static_cast<float>(DefaultPhysicalMaterialFriction);
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0,
                   Help = "Static friction. Kept for import; the solver uses friction only.")
    float staticFriction = static_cast<float>(DefaultPhysicalMaterialStaticFriction);
    // 반발 계수다([0, 1]).
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0, Max = 1)
    float restitution = static_cast<float>(DefaultPhysicalMaterialRestitution);
    // 밀도(g/cm³)다(0 이상 — 형상 질량).
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0, Units = "GramsPerCubicCentimeter",
                   FixedUnits)
    float density = static_cast<float>(DefaultPhysicalMaterialDensity);
    // 질량 거듭제곱이다(UE RaiseMassToPower — [0.1, 1]).
    ROCKS_PROPERTY(Edit, Category = "Advanced", Min = 0.1, Max = 1,
                   Help = "Exponent applied to the solid mass so large objects weigh less.")
    float raiseMassToPower = static_cast<float>(DefaultPhysicalMaterialRaiseMassToPower);
    // 접촉 결합 방식이다(두 재질 가운데 큰 값 — UE ChooseCombineMode).
    ROCKS_PROPERTY(Edit, Category = "Physical Material")
    CombineMode frictionCombineMode = CombineMode::Average;
    ROCKS_PROPERTY(Edit, Category = "Physical Material")
    CombineMode restitutionCombineMode = CombineMode::Average;
    // 잠듦 문턱이다(0 이상 — 값만 보존).
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0, Units = "CentimetersPerSecond",
                   Help = "Kept for import; the physics scene uses one sleep threshold.")
    float sleepLinearVelocityThreshold = DefaultSleepLinearVelocityThreshold;
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0, Units = "RadiansPerSecond",
                   Help = "Kept for import; the physics scene uses one sleep threshold.")
    float sleepAngularVelocityThreshold = DefaultSleepAngularVelocityThreshold;
    ROCKS_PROPERTY(Edit, Category = "Physical Material", Min = 0,
                   Help = "Kept for import; the physics scene uses one sleep threshold.")
    int32 sleepCounterThreshold = DefaultSleepCounterThreshold;
    // 표면 종류다(UE EPhysicalSurface — 0 = Default, 1–62 = 프로젝트 표면, 이름 표는 PH7b).
    ROCKS_PROPERTY(Edit, Category = "Physical Properties", Max = 62,
                   Help = "Surface type: 0 is Default, 1 to 62 name the project's Physical Surface "
                          "entries.")
    uint8 surfaceType = DefaultPhysicalSurface;

    // 값이 범위 안인지다(마찰·정지 마찰·밀도·잠듦 문턱은 유한한 0 이상, 반발 [0, 1], 질량 거듭제곱
    // [0.1, 1], 표면 62 이하 — IsValidBodyMaterial과 같은 범위에 잠듦 문턱을 더한다). 오류:
    // 범위 밖 InvalidArgument(UE는 편집기가 자른다 — Rocks는 해석 때 거부하고 다음 우선순위로).
    Result<void> Validate() const noexcept;

    // body 재질 값으로 바꾼다(source = 이 에셋의 id — 대표 에셋이 아니면 null이라 기본 재질로
    // 보이므로 InvalidArgument). 오류: Validate의 오류, 대표 에셋이 아님(InvalidArgument). 실패하면
    // out을 바꾸지 않는다.
    Result<void> MakeBodyMaterial(BodyMaterial& out) const noexcept;
};

// registry의 object를 PhysicalMaterial로 읽어 body 재질 값으로 바꾼다(메시 물리 재질·override
// 해석이 쓴다 — 에셋 Registry 접근 범위 안에서 부른다). 오류: object를 열지 못함(Resolve의 오류 —
// 다른 클래스면 TypeMismatch), MakeBodyMaterial의 오류. 실패하면 out을 바꾸지 않는다.
ROCKS_PHYSICSASSETS_API Result<void> ReadPhysicalBodyMaterial(ObjectRegistry& registry,
                                                              const ObjectAccessContext& access,
                                                              ObjectHandle object,
                                                              BodyMaterial& out) noexcept;

} // namespace rocks
