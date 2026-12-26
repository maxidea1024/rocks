#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <Object/StructRefArray.h>
#include <SmartObjects/SmartObjectBehaviorDefinition.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectParameterBinding.h>
#include <SmartObjects/SmartObjectSlotDefinition.h>
#include <SmartObjects/SmartObjectTagFilteringPolicy.h>
#include <SmartObjects/SmartObjectTagMergingPolicy.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldConditionQuery.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
struct SmartObjectSettings;

// 자리의 위치, 받는 사용자, 할 일을 적은 에셋이다(UE USmartObjectDefinition —
// Docs/Design/SmartObject 3.1절). 편집 데이터만 저장하고, 실행에는 BuildSmartObjectTemplate으로
// 만든 사본을 여러 객체가 같이 쓴다. 자리·조건·행동은 이 에셋의 하위 객체다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_SMARTOBJECTS_API SmartObjectDefinition final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectDefinition(Allocator& allocator) noexcept
        : slots(allocator), defaultBehaviors(allocator), preconditions(allocator),
          userTagFilter(allocator), activityTags(allocator), definitionData(allocator),
          parameterBindings(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    ObjectRefArray<SmartObjectSlotDefinition> slots;
    // 자리에 행동이 없을 때 쓰는 행동이다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    ObjectRefArray<SmartObjectBehaviorDefinition> defaultBehaviors;
    // 객체를 고를 수 있는지 보는 조건이다. 자리의 조건보다 먼저 본다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") WorldConditionQuery preconditions;
    // 이 정의의 모든 조건 식이 쓰는 스키마다(UE WorldConditionSchemaClass).
    // InitializeNewSmartObjectDefinition이 채운다. 조건이 있는데 비어 있으면 만들기 Error다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    ObjectRef<SmartObjectConditionSchema> conditionSchema;
    // 사용자 태그가 맞아야 할 질의다. 비면 누구나 쓴다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") tags::TagQuery userTagFilter;
    // 이 객체로 할 수 있는 일의 태그다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") tags::TagSet activityTags;
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    SmartObjectTagFilteringPolicy userTagsFilteringPolicy = SmartObjectTagFilteringPolicy::Override;
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    SmartObjectTagMergingPolicy activityTagsMergingPolicy = SmartObjectTagMergingPolicy::Override;
    // 객체 단위의 자유 값이다. 예: 게임이 정한 가격이나 아이콘.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") Array<InstancedStruct<>> definitionData;
    // 정의를 쓰는 컴포넌트가 바꿀 수 있는 값과 그 기본값이다(7.3절). World의 객체를 가리키는
    // 형식은 받지 않는다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject") PropertyBag parameters;
    // 매개변수를 정의 안의 값에 넣는 규칙이다. 적힌 순서대로 넣는다.
    ROCKS_PROPERTY(Edit, Category = "SmartObject")
    StructRefArray<SmartObjectParameterBinding> parameterBindings;
};

// 새로 만든 정의에 프로젝트 설정의 정책과 기본 조건 스키마를 채운다. 에셋을 만드는 쪽(편집기)이 한
// 번 부른다. 저장한 에셋은 설정이 바뀌어도 따라가지 않는다. 이미 스키마가 있으면 그대로 둔다.
//
// 사용 예:
//   auto made = registry.NewObject<SmartObjectDefinition>(access, type, package, "");
//   (void)InitializeNewSmartObjectDefinition(registry, access, made.Value().Handle(), *settings);
//
// 오류: definition이 정의가 아니거나 읽지 못함, 스키마 객체 만들기의 오류.
ROCKS_SMARTOBJECTS_API Result<void>
InitializeNewSmartObjectDefinition(ObjectRegistry& assets, const ObjectAccessContext& access,
                                   ObjectHandle definition,
                                   const SmartObjectSettings& settings) noexcept;

} // namespace rocks
