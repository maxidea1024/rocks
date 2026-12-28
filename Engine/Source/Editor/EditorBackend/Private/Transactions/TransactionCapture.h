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

// target에 뜬 값과 object의 값을 맞바꾼다(뜬 객체와 다른 객체여도 된다 — 같은 필드·같은 모양).
// 실패하면 둘 다 그대로다. 필드 통지와 편집 관찰자는 부르지 않는다. 오류는 AssignDetachedValues와
// 같다.
Result<void> ExchangeFields(Allocator& allocator, ObjectRegistry& registry,
                            const ObjectAccessContext& access, ObjectHandle object,
                            TransactionTarget& target) noexcept;

} // namespace rocks::editor::detail
