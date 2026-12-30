#pragma once

#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <SmartObjects/SmartObjectDefinitionParameters.h>
#include <World/SoftEntityId.h>

namespace rocks {

class SmartObjectDefinition;

// 모음이 아는 객체 하나다(UE FSmartObjectCollectionEntry — Docs/Design/SmartObject 7.4절). 경계와
// 태그는 정의에서 계산한다. 레벨을 저장할 때 채운다.
ROCKS_STRUCT()
struct SmartObjectCollectionEntry {
    ROCKS_GENERATED_BODY()

    explicit SmartObjectCollectionEntry(Allocator& allocator) noexcept
        : component(allocator), definitionAsset(allocator), definitionParameters(allocator) {
    }

    // 대상 SmartObjectComponent다. 모음의 Level 기준이다.
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Smart Object") SoftEntityId component;
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Smart Object")
    SoftObjectRef<SmartObjectDefinition> definitionAsset;
    // 그 컴포넌트가 바꾼 매개변수다(7.3절).
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Smart Object")
    SmartObjectDefinitionParameters definitionParameters;
    // 레벨 좌표의 transform이다. 레벨을 옮겨 편입하면 그만큼 옮긴다.
    ROCKS_PROPERTY(Edit, ReadOnly, Category = "Smart Object") Transform transform;
};

} // namespace rocks
