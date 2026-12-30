#pragma once

#include <Core/Text/Name.h>
#include <CurveAssets/CurveTableAsset.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

// 레벨에 따라 달라지는 수다(UE FScalableFloat — Docs/Design/Abilities 3.2절). 테이블이 비면
// value이고, 있으면 value × row 행을 레벨에서 읽은 값이다. 행의 범위 밖은 커브의 바깥 규칙을
// 따른다. table은 ObjectRegistry::SetReference로 바꾼다.
//
// 강한 참조가 들어 있어 리플렉션 클래스의 직접 필드로만 둔다.
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Category = "Damage") LeveledValue damage{25.0f};
ROCKS_STRUCT()
struct LeveledValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Leveled Value") float value = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Leveled Value", DisplayName = "Curve Table")
    ObjectRef<CurveTableAsset> table{};
    ROCKS_PROPERTY(Edit, Category = "Leveled Value", DisplayName = "Row Name") Name row {};
};

} // namespace rocks
