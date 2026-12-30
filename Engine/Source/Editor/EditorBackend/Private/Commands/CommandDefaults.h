#pragma once

#include <Core/Containers/Array.h>
#include <Meta/PropertyPathSchema.h>
#include <Meta/TypeSchema.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>

// 명령이 새로 만드는 값의 기본 값이다(Docs/Design/RocksStrata 29장 ST6b3b 세부 2·ST6b3c 세부 2 —
// EditContainer의 새 원소·키, SetOptional의 단일 값 기본 값). 모듈 내부 전용이다.
namespace rocks::editor {

// 새 enum 값이다: Flags enum은 0(UE 영 메모리), 아니면 값 0 열거자가 있으면 0, 없으면 첫 열거자다
// (Rocks 경로 쓰기는 열거자가 아닌 값을 받지 않는다). 오류: enum 조회 오류, 열거자 없음 NotFound.
Result<int64> DefaultEnumValue(TypeRegistry& types, TypeId type) noexcept;

// 새 단일 값이다(UE 영 값 — 0·false·빈 글자·Name None·null 참조·영 Guid, enum은 DefaultEnumValue).
// 참조의 기대 타입은 값이 아니므로 두지 않는다. present는 참이다. 오류는 DefaultEnumValue와 같다.
Result<void> MakeDefaultValue(TypeRegistry& types, ValueType type, FieldValue& out) noexcept;

// 새 Set 원소·Map 키의 wire 정규형을 out 끝에 붙인다(영 키 — enum은 DefaultEnumValue).
Result<void> AppendDefaultKey(TypeRegistry& types, ValueType type, Array<uint8>& out) noexcept;

// container 끝 단계를 Index index로 바꾼 경로를 steps에 짓는다(steps는 MaxPropertyPathSteps 칸,
// 키는 container 것).
PropertyPath IndexPath(PropertyPath container, uint32 index, PathStep* steps) noexcept;

// path 끝 단계의 선택자를 뗀 필드 경로를 steps에 짓는다(18.6절 6단계 필드 몫 — 원소 경로의 필드).
PropertyPath FieldPath(PropertyPath path, PathStep* steps) noexcept;

} // namespace rocks::editor
