#pragma once

#include <Base/Compiler.h>
#include <Mesh/SkeletalMesh/Clothing/ClothConfig.h>

namespace rocks {

// 천 데이터 설정에 그 UE 속성이 있는지다(Docs/Design/ClothSimulation 13.6.1절 표 "있음 조건" — UE
// 설정 속성은 조건이 맞을 때만 만들어지고, 없는 속성 쓰기는 아무것도 안 한다). interactor가 쌓은
// 값을 넣기 전에 본다. 표에 없는 칸은 늘 있다.
//
// 사용 예:
//   const ClothRuntimeProperties properties = MakeClothRuntimeProperties(data.config);
//   if (properties.tether) {
//       settings.tetherScale = scale;
//   }
struct ClothRuntimeProperties {
    // EdgeSpringStiffness다.
    bool edgeSpring = false;
    // BendingSpringStiffness다(spring 굽힘 — useBendingElements 거짓).
    bool bendingSpring = false;
    // BendingElementStiffness·BucklingRatio·BucklingStiffness다(element 굽힘).
    bool bendingElement = false;
    // AreaSpringStiffness다.
    bool areaSpring = false;
    // TetherStiffness·TetherScale이다.
    bool tether = false;
    // AnimDriveStiffness·AnimDriveDamping이다.
    bool animDrive = false;
    // OuterDrag·OuterLift다.
    bool outerDrag = false;
    bool outerLift = false;
};

// 데이터 설정에서 속성 있음을 정한다. 구속 만들기와 같은 규칙이다(켬 = 가중 값 low > 0 ∨ high > 0).
ROCKS_CLOTH_API ClothRuntimeProperties
MakeClothRuntimeProperties(const ClothConfig& config) noexcept;

} // namespace rocks
