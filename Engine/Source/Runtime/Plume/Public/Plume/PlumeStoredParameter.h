#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자산에 저장한 매개변수 하나다(Docs/Design/Plume/04-AssetModel.ko.md 4.11.2절). type은
// PlumeTypeRegistry 이름(내장은 "float"·"vec3"·"position" 같은 고정 이름)이다. value는 타입
// layout의 값 byte(position은 double 3개 24 byte, double은 8 byte)이고 Object·DataPort 타입은 비어
// 있다 — 객체는 자산의 객체 표에 매개변수 순서대로 있다. 저장소와 오가는 함수는
// PlumeParameterArchive.h다.
ROCKS_STRUCT()
struct PlumeStoredParameter {
    ROCKS_GENERATED_BODY()

    explicit PlumeStoredParameter(Allocator& allocator) noexcept : value(allocator) {
    }

    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
    ROCKS_PROPERTY() Array<uint8> value;
};

} // namespace rocks
