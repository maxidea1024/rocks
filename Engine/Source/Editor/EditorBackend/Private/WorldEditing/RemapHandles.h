#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class ObjectRemapTable;

} // namespace rocks::editor

// 구조 기록이 쥔 handle을 reload remap으로 바꾸는 도우미다(Docs/Design/RocksStrata/
// 15-Transactions.ko.md 15.13절 4).
namespace rocks::editor::detail {

// list에 ended handle이 있는지다.
bool AnyHandleEnded(Span<const ObjectHandle> list, const ObjectRemapTable& table) noexcept;

// handle 하나를 바꾸고 바뀌었는지를 돌려준다(ended는 null).
bool MapHandle(ObjectHandle& handle, const ObjectRemapTable& table) noexcept;

// list의 handle을 제자리에서 바꾼다(ended는 null). 바뀌었는지를 돌려준다.
bool MapHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept;

// list의 handle을 바꾸고 ended handle을 뺀다(순서 유지 — 제자리, 할당 없음). 바꿨거나 뺐는지를
// 돌려준다.
bool MapLiveHandles(Array<ObjectHandle>& list, const ObjectRemapTable& table) noexcept;

} // namespace rocks::editor::detail
