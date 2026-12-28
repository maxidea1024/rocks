#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <EditorFramework/ClassPicker/ClassChoice.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class TypeLease;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

// 후보를 더 거르는 함수다. 거짓이면 뺀다.
using ClassChoiceFilter = Delegate<bool(const TypeLease&)>;

// base와 그 하위 클래스 가운데 사람이 고를 수 있는 것을 out에 담는다(먼저 비운다 —
// Docs/Design/RocksStrata 56.3절). Abstract, Deprecated, HiddenInPicker는 뺀다. 차례는 원문 표시
// 이름, 같으면 TypeId다.
//
// - filter: 묶지 않으면 모두 받는다. 부르는 동안만 쓴다.
// - 오류: 등록되지 않은 base NotFound, 등록부 오류, 할당 실패 OutOfMemory. 실패하면 out은 빈다.
//
// 사용 예:
//   Array<ClassChoice> choices(allocator);
//   auto got = CollectClassChoices(types, ObjectTypeIdOf<TerrainEditLayer>(), {}, choices);
ROCKS_EDITORFRAMEWORK_API Result<void> CollectClassChoices(TypeRegistry& types, TypeId base,
                                                           const ClassChoiceFilter& filter,
                                                           Array<ClassChoice>& out) noexcept;

} // namespace rocks::editor
