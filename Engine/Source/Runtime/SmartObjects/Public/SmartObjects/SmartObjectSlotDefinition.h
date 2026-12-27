#pragma once

#include <Base/Compiler.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectSlotShape.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldConditionQuery.h>

namespace rocks {

// 자리 하나의 저장 값이다(UE FSmartObjectSlotDefinition — Docs/Design/SmartObject 3.2절, SMOD11).
// SmartObjectDefinition의 하위 객체다. 예: 벤치의 왼쪽 자리.
ROCKS_CLASS()
class ROCKS_SMARTOBJECTS_API SmartObjectSlotDefinition final : public Object {
    ROCKS_GENERATED_BODY()

public:
    static constexpr float DefaultDebugSize = 40.0f;

    explicit SmartObjectSlotDefinition(Allocator& allocator) noexcept
        : userTagFilter(allocator), activityTags(allocator), runtimeTags(allocator),
          selectionConditions(allocator), behaviors(allocator), definitionData(allocator) {
    }

    // 정의 안에서 비지 않고 겹치지 않는 id다. 순서를 바꿔도 같은 자리를 가리킨다.
    ROCKS_PROPERTY(Edit, Category = "Slot") Guid id;
#if ROCKS_WITH_EDITOR_DATA
    // 편집기에 보이는 이름이다.
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Slot") Name name;
    // 레벨 에디터가 자리를 그리는 색과 모양과 크기(cm)다(8.2절). 크기는 원의 반지름이고, 사각형이면
    // 변의 절반이다.
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Debug") Color debugColor = Color::Yellow();
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Debug")
    SmartObjectSlotShape debugShape = SmartObjectSlotShape::Circle;
    ROCKS_PROPERTY(Edit, EditorOnly, Category = "Debug", Min = 1, Units = "Centimeters",
                   Help = "Radius of the circle, or half of the side of the rectangle.")
    float debugSize = DefaultDebugSize;
#endif
    // 객체 기준 위치(cm)와 방향이다.
    ROCKS_PROPERTY(Edit, Category = "Slot") Vec3d offset;
    ROCKS_PROPERTY(Edit, Category = "Slot") Rotator<double> rotation;
    // 시작할 때 켜져 있는지다.
    ROCKS_PROPERTY(Edit, Category = "Slot") bool enabled = true;
    // 사용자 태그가 맞아야 할 질의다. 객체의 질의와 정책으로 합친다(3.4절).
    ROCKS_PROPERTY(Edit, Category = "Slot") tags::TagQuery userTagFilter;
    // 이 자리에서 할 수 있는 일의 태그다. 객체의 태그와 정책으로 합친다.
    ROCKS_PROPERTY(Edit, Category = "Slot") tags::TagSet activityTags;
    // 실행 상태의 자리 태그가 시작하는 값이다.
    ROCKS_PROPERTY(Edit, Category = "Slot") tags::TagSet runtimeTags;
    // 자리를 고를 수 있는지 보는 조건이다.
    ROCKS_PROPERTY(Edit, Category = "Slot") WorldConditionQuery selectionConditions;
    // 이 자리에서 할 일이다. 없으면 정의의 defaultBehaviors를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Slot")
    ObjectRefArray<SmartObjectBehaviorDefinition> behaviors;
    // 자리 단위의 자유 값이다(UE DefinitionData). 입구와 자리 연결을 여기에 넣는다(5.1절).
    ROCKS_PROPERTY(Edit, Category = "Slot") Array<InstancedStruct<>> definitionData;
};

} // namespace rocks
