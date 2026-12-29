#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyWriter.h>

namespace rocks::exchange_detail {

// 표에 적은 속성 name을 덤프나 표의 값 value로 쓴다(Docs/Design/UnrealExchange 28.8절). 열거형은
// 열거자의 이름으로 적는다. 오류: 없는 속성 NotFound, 맞지 않는 값이나 표에 적을 수 없는 종류의
// 속성 TypeMismatch, 곡선이 아닌 값을 곡선에 쓰면 CorruptData, writer의 오류.
Result<void> WriteExchangeRigProperty(nodegraph::NodePropertyWriter& writer,
                                      const TypeSchema& schema, StringView name, JsonValue value,
                                      Allocator& allocator) noexcept;

} // namespace rocks::exchange_detail
