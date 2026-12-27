#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장하는 값 하나다(Docs/Design/AnimationGraph 13.2절). 파라미터의 기본값, 핀에 적은 값, 상수
// 노드의 속성이 이 struct를 쓴다.
//
// 타입은 이 값을 가진 쪽이 안다. 그 타입이 쓰는 칸만 적고 나머지는 기본값으로 둔다. Float는 x,
// Vec2는 x와 y, Vec3는 x·y·z다.
ROCKS_STRUCT()
struct AnimationGraphValue {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Value") bool boolValue = false;
    ROCKS_PROPERTY(Edit, Category = "Value") int32 intValue = 0;
    ROCKS_PROPERTY(Edit, Category = "Value") float x = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Value") float y = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Value") float z = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Value") Name name;
};

} // namespace rocks
