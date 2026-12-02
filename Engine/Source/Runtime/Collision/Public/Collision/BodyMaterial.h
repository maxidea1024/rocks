#pragma once

#include <Base/Types.h>
#include <Collision/CombineMode.h>
#include <Core/Math/MathUtility.h>
#include <Object/AssetId.h>

namespace rocks {

// UE UPhysicalMaterial 기본값이다(PhysicalMaterial.cpp:42-60 — 재질이 없는 body, PhysicsModule
// 7.1.15·7.1.31절): 마찰·정지 마찰·반발·밀도(g/cm³)·질량 거듭제곱(RaiseMassToPower).
inline constexpr double DefaultPhysicalMaterialFriction = 0.7;
inline constexpr double DefaultPhysicalMaterialStaticFriction = 0.0;
inline constexpr double DefaultPhysicalMaterialRestitution = 0.3;
inline constexpr double DefaultPhysicalMaterialDensity = 1.0;
inline constexpr double DefaultPhysicalMaterialRaiseMassToPower = 0.75;
// 기본 표면 종류다(UE SurfaceType_Default)와 표면 번호 상한(UE SurfaceType62)이다.
inline constexpr uint8 DefaultPhysicalSurface = 0;
inline constexpr uint8 MaxPhysicalSurface = 62;
// 질량 거듭제곱 범위다(UE RaiseMassToPower ClampMin 0.1·ClampMax 1 — 검증 범위).
inline constexpr double MinRaiseMassToPower = 0.1;
inline constexpr double MaxRaiseMassToPower = 1.0;

// body 부분의 물리 재질 값이다(Docs/Design/PhysicsModule 7.1.31절 PH7a1 — UE UPhysicalMaterial
// 가운데 물리가 쓰는 값). 물리 장면은 에셋을 모르고 이 값만 받는다(재질 에셋은 PhysicsAssets
// PhysicalMaterial이 이 값을 만들고 컴포넌트가 해석한다 — PH7a2, 둘이 함께 쓰도록 Collision에
// 둔다). 기본값은 UE 기본 물리 재질이다. source가 null이면 엔진 기본 재질로 보고 결합 방식은 장면
// 물리 설정 값을 쓴다(두 mode 칸은 보지 않는다 — Rocks 확장, UE 5.8 기본 재질은 늘 Average). 재질
// 에셋에서 해석한 값은 source가 그 에셋이고 자기 결합 방식을 쓴다.
//
// 사용 예(재질 에셋에서 해석한 값 — source가 있어야 결합 방식이 쓰인다):
//   BodyMaterial ice;
//   ice.friction = 0.05;
//   ice.frictionCombineMode = CombineMode::Min;
//   ice.source = iceAsset;
//   desc.material = ice;
struct BodyMaterial {
    // 마찰 계수다(접촉 결합 — 두 재질의 결합 방식 가운데 큰 값, UE ChooseCombineMode).
    double friction = DefaultPhysicalMaterialFriction;
    // 정지 마찰 계수다(UE StaticFriction — Jolt는 마찰이 하나라 쓰지 않는다, 값은 보존).
    double staticFriction = DefaultPhysicalMaterialStaticFriction;
    // 반발 계수다([0, 1]).
    double restitution = DefaultPhysicalMaterialRestitution;
    // 밀도(g/cm³)다(형상 밀도 — 질량).
    double density = DefaultPhysicalMaterialDensity;
    // 질량 거듭제곱이다(UE RaiseMassToPower — 검증 범위 [0.1, 1], 질량 계산은 (0, 1]로 자른다).
    double raiseMassToPower = DefaultPhysicalMaterialRaiseMassToPower;
    CombineMode frictionCombineMode = CombineMode::Average;
    CombineMode restitutionCombineMode = CombineMode::Average;
    // 표면 종류다(UE EPhysicalSurface — 0 = Default, 1–62 = 프로젝트 표면).
    uint8 surfaceType = DefaultPhysicalSurface;
    // 원천 물리 재질 에셋이다(없으면 null — 기본 재질, hit 결과용 PH7b).
    AssetId source{};

    bool operator==(const BodyMaterial&) const noexcept = default;
};

// 재질 값이 물리에 넣을 수 있는지다(PhysicsModule 7.1.31절 — 마찰·정지 마찰·밀도는 유한한 0 이상,
// 반발은 [0, 1], 질량 거듭제곱은 [0.1, 1], 표면은 62 이하). 장면 접점과 재질 에셋 검증이 쓴다.
inline bool IsValidBodyMaterial(const BodyMaterial& material) noexcept {
    const auto nonNegative = [](double value) noexcept {
        return math::IsFinite(value) && value >= 0.0;
    };
    return nonNegative(material.friction) && nonNegative(material.staticFriction) &&
           nonNegative(material.density) && math::IsFinite(material.restitution) &&
           material.restitution >= 0.0 && material.restitution <= 1.0 &&
           math::IsFinite(material.raiseMassToPower) &&
           material.raiseMassToPower >= MinRaiseMassToPower &&
           material.raiseMassToPower <= MaxRaiseMassToPower &&
           material.surfaceType <= MaxPhysicalSurface;
}

} // namespace rocks
