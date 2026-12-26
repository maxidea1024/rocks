#pragma once

#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::detail {

// field가 수치(AttributeValue 값 필드)인지다.
bool IsAttributeField(const FieldSchema& field) noexcept;

// 에셋과 로그에 적는 수치의 이름이다. 스키마가 살아 있는 동안 유효하다.
StringView AttributeFieldName(const FieldSchema& field) noexcept;

} // namespace rocks::detail
