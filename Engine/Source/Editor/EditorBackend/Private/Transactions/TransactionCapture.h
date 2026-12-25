#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/Transaction.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>

namespace rocks {
class ObjectRegistry;
}

// 기록부가 객체의 필드를 떠 두는 공용 함수다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.4절).
namespace rocks::editor::detail {

// 객체를 통째로 뜰 때 드는 필드인지다. 저장하지 않는 필드(Transient)와 이벤트는 들지 않는다.
bool IsCapturedField(const FieldSchema& field) noexcept;

// object의 최상위 필드 field의 지금 내용을 made에 기록한다(값 상자 — 강한 참조 필드는 참조 기록,
// 17.11절 ST4c3b). 두 기록 모두 받지 않는 모양이면 Unsupported다.
Result<void> CaptureField(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext& access, ObjectHandle object, Guid field,
                          TransactionField& made) noexcept;

} // namespace rocks::editor::detail
