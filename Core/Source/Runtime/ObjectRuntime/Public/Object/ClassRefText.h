#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// text가 TypeId 텍스트(36자 소문자 Guid 표기 또는 rocksids의 32자 소문자 16진)면 out에 읽고 참이다.
// 등록 여부는 보지 않는다. ParseClassReferenceText(<Object/ClassRef.h>)가 쓰는 규칙이고, 등록되지
// 않은 클래스를 다른 표에서 찾는 쪽(<Engine/PendingClassSource.h>)이 같은 규칙으로 읽을 때 쓴다.
// 거짓이면 out은 그대로다.
ROCKS_OBJECTRUNTIME_API bool ParseClassTypeIdText(StringView text, TypeId& out) noexcept;

} // namespace rocks
