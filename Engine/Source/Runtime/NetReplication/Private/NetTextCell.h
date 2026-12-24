#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Localization/Text.h>

// Text 값을 이력째 byte로 옮긴다(Docs/Design/GameNetworking 6.3·6.16절). byte는 wire
// Text(<Serialization/TextWire.h>)이고, 빈 Text는 빈 byte 열이다.
namespace rocks::net::text_cell {

// 오류: maximumBytes나 이력 한도를 넘으면 CapacityExceeded, 메타데이터 문구가 있으면 Unsupported,
// OutOfMemory. out은 비어 있어야 한다.
Result<void> Encode(const Text& text, usize maximumBytes, Array<uint8>& out) noexcept;

// 상대가 보낸 byte가 온전한 문구 하나인지다. 만들지 않고 본다.
bool IsValid(Span<const uint8> bytes) noexcept;

// IsValid를 통과한 byte로 문구를 만든다. 이쪽에 없는 코드 문구는 함께 온 원문을 보이며 로그를
// 남기지 않는다.
Result<Text> Decode(Span<const uint8> bytes) noexcept;

} // namespace rocks::net::text_cell
