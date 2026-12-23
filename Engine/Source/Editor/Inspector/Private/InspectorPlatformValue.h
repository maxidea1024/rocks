#pragma once

#include <Core/Containers/Array.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>

// 플랫폼별 값 struct(PerPlatformFloat·PerPlatformInt32·PerPlatformBool — AssetRuntime)를 알아보는
// 몫이다(Docs/Design/RocksStrata 29장 ST6d 세부 10 ST6d8).
namespace rocks::editor {

// 플랫폼별 값 struct의 두 필드다: 기본값과, TargetProfile id(Name) → 값 Map.
struct InspectorPlatformFields {
    const FieldSchema* defaultValue = nullptr;
    const FieldSchema* overrides = nullptr;
};

// type의 struct view가 플랫폼별 값이면 두 필드를 out에 두고 참이다. 다른 형이거나 필드가 없으면
// 거짓이다(보통 struct 행이 된다).
bool FindPlatformFields(ValueType type, StructView view, InspectorPlatformFields& out) noexcept;

// 덮어쓰기 이름 하나다: 경로 키 wire(Name)와, 일부 대상에만 있는지.
struct InspectorPlatformName {
    Array<uint8> wire;
    bool partial = false;
};

// 머리 행 하나의 덮어쓰기 이름이다: 처음 본 순서의 합집합(대소문자만 다른 이름은 하나 — Name 비교와
// 같다)과, 대상마다의 목록(순서 포함) 해시(0이 아니다).
struct InspectorPlatformNames {
    explicit InspectorPlatformNames(Allocator& allocator) noexcept : names(allocator) {
    }

    Array<InspectorPlatformName> names;
    uint64 hash = 0;
};

} // namespace rocks::editor
