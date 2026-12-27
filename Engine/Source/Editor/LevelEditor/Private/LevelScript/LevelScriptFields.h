#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 레벨 스크립트의 참조 필드 하나다.
struct LevelScriptField {
    explicit LevelScriptField(Allocator& allocator) noexcept : name(allocator), type(allocator) {
    }

    // 원문의 필드 이름이다.
    String name;
    // 필드가 받는 클래스의 도구 이름이다(`Props.Door.Door`, 제한이 없으면 `Object`).
    String type;
};

// schema에서 이름이 name이고 편집기가 값을 넣을 수 있는 객체 참조 필드를 찾는다. 기반 클래스의
// 필드도 찾는다. 없거나 그런 필드가 아니면 null이다. 결과는 schema의 것이다.
const FieldSchema* FindLevelScriptField(const TypeSchema& schema, StringView name) noexcept;

// script의 객체 참조 필드(FindLevelScriptField가 찾는 것) 가운데 지금 actor를 가리키는 것을 기반
// 클래스부터 선언한 순서로 out에 둔다. 오류: 객체를 읽지 못함, 할당 실패(out은 비어 있다).
//
// 사용 예:
//   Array<LevelScriptField> fields(allocator);
//   auto found = FindLevelScriptFieldsOf(world, world.GetLevelScript(level), gate, fields);
Result<void> FindLevelScriptFieldsOf(World& world, ObjectHandle script, ObjectHandle actor,
                                     Array<LevelScriptField>& out) noexcept;

// object의 참조 필드 field가 가리키는 객체다(없으면 null handle). 오류: 읽기의 원인.
Result<ObjectHandle> ReadLevelScriptField(World& world, ObjectHandle object, Guid field,
                                          Allocator& allocator) noexcept;

} // namespace rocks::editor
