#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
class TypeLease;

} // namespace rocks

namespace rocks::ui {

// 필드가 객체 배열(ObjectRefArray<T> — 스키마 값 Array, 원소 ObjectReference)인지다. elementType이
// 있으면 원소 클래스를 쓴다(빈 값은 Object — ObjectRefArray<Object>).
ROCKS_UIWIDGET_API bool IsObjectArrayField(const TypeLease& type, Guid field,
                                           TypeId* elementType = nullptr) noexcept;

// object의 객체 배열 필드 field를 원소 순서대로 out에 읽는다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.4절 6항 a — 목록 결합과 트리 childrenField가 쓴다).
// 리플렉션 경로 API(PathReadReferences)로 한 번에 읽는다. null 원소도 싣는다. 소유 스레드에서
// 부른다.
//
// 오류: 죽은 객체는 그 오류, 필드 없음 NotFound, 객체 배열이 아님 TypeMismatch, 경로 오류는
// 그대로, 할당 실패 OutOfMemory. 실패하면 out은 그대로다.
ROCKS_UIWIDGET_API Result<void> ReadObjectArrayField(ObjectRegistry& objects, ObjectHandle object,
                                                     Guid field, Array<ObjectHandle>& out) noexcept;

} // namespace rocks::ui
