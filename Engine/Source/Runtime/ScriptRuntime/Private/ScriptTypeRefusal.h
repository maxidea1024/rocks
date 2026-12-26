#pragma once

#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

namespace rocks::detail {

// TypeRegistry가 Sparks 클래스 schema의 등록을 거부한 까닭을 reason에 영어로 붙인다. 상속한 엔진
// 필드와 이름이 겹친 것이면 두 이름을 말한다(컴파일러는 schema에 없는 엔진 필드를 모른다). what은
// 거부한 대상이다("it" 또는 "its new revision").
//
// 사용 예:
//   AppendClassRefusal(reason, className, schema, registered.Error(), "it");
void AppendClassRefusal(StringBuilderBase& reason, StringView className, const TypeSchema& schema,
                        ErrorCode error, StringView what) noexcept;

} // namespace rocks::detail
