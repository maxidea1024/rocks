#pragma once

#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// navmesh area 하나의 정의다(UE UNavArea 하위 클래스의 기본값 — Docs/Design/Navigation 3.6절 NV3a,
// ND9). 기본 area 넷(Null·Obstacle·LowHeight·Default)은 NavAreaTable이 고정 값으로 두고, 프로젝트
// area는 NavigationSettings areas에 이 값으로 더한다. area를 가리킬 때는 이름을 쓴다(ND11 — 같은
// name pool이어야 한다).
//
// 사용 예:
//   NavAreaDefinition road;
//   road.name = names.TryIntern("Road").Value();
//   road.defaultCost = 0.5f;
//   road.drawColor = Color(255, 200, 0);
ROCKS_STRUCT()
struct NavAreaDefinition {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Area", Help = "Area name used by modifiers and filters.")
    Name name;
    // 이 area poly를 지나는 거리 1 cm의 비용이다(0 이상, 유한 — UE DefaultCost).
    ROCKS_PROPERTY(Edit, Category = "Area")
    float defaultCost = 1.0f;
    // 다른 area에서 이 area로 들어올 때 한 번 더하는 비용이다(0 이상, 유한 — UE
    // FixedAreaEnteringCost).
    ROCKS_PROPERTY(Edit, Category = "Area")
    float fixedAreaEnteringCost = 0.0f;
    // 디버그 표시 색이다(UE DrawColor — 기본 UE FColor::Magenta).
    ROCKS_PROPERTY(Edit, Category = "Area")
    Color drawColor = Color(255, 0, 255);
    // poly flag다(UE AreaFlags — 0이면 걸을 수 없다, 기본 1). filter include·exclude flag와 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Area")
    uint16 areaFlags = 1;
};

} // namespace rocks
