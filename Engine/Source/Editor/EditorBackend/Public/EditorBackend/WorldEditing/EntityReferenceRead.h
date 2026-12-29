#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/EntityReferenceValue.h>
#include <Object/ObjectHandle.h>
#include <Object/PropertyPath.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// object가 속한 Level이다. SoftEntityId 값은 그 값을 가진 객체의 Level을 기준으로 뜻이
// 정해지므로(World::MakeEntityRef, World::Resolve의 referrerLevel) 읽고 쓰기 전에 구한다. Actor,
// Component, 그 아래 객체와 Level 바로 아래 객체(레벨 스크립트)를 받는다. Level에 속하지 않으면
// null이다.
//
// 사용 예:
//   auto ref = world.MakeEntityRef(allocator, target, LevelOfReferrer(world, component));
ROCKS_EDITORBACKEND_API ObjectHandle LevelOfReferrer(World& world, ObjectHandle object) noexcept;

// object의 path에 있는 SoftEntityId 값을 object의 Level 기준으로 푼다. path는 그 값까지의 경로다
// (필드, struct 멤버, 배열 원소, Map 값). World를 바꾸지 않는다.
//
// 오류: path의 끝이 SoftEntityId가 아니면 그 경로 읽기의 오류, 경로가 너무 길면
// CapacityExceeded, 할당 실패 OutOfMemory.
//
// 사용 예:
//   auto value = ReadEntityReference(world, component, path, allocator);
//   if (value && value.Value().isMissing) { /* 로드되지 않은 레벨의 객체 */ }
ROCKS_EDITORBACKEND_API Result<EntityReferenceValue>
ReadEntityReference(World& world, ObjectHandle object, PropertyPath path,
                    Allocator& allocator) noexcept;

// object의 path에 있는 SoftEntityId 값이 어느 Actor의 것인지다. 가리키는 Component가 없어졌어도 그
// Actor가 있으면 그 Actor다(레벨을 저장할 때 보는 것도 Actor다). 비었거나 Actor가 없으면 null이다.
// 인자와 오류는 ReadEntityReference와 같다.
ROCKS_EDITORBACKEND_API Result<ObjectHandle> ReadReferencedActor(World& world, ObjectHandle object,
                                                                 PropertyPath path,
                                                                 Allocator& allocator) noexcept;

} // namespace rocks::editor
