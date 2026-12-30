#pragma once

#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

// 설정 번역의 값 규칙이다(Docs/Design/UnrealExchange 10.6절 8번 — ExchangeSettings.cpp에 정의).
// 머티리얼 그래프 노드 속성(8.7절 14번 3)이 같은 규칙을 쓴다.
namespace rocks::exchange_settings {

// UE bool 프로퍼티 이름의 접두 b를 뗀 키다(bFlipGreenChannel → FlipGreenChannel).
StringView RocksKey(StringView key) noexcept;

// UE enum 값 이름의 접두(첫 `_`까지, 대문자·숫자만, 뒤가 비지 않음)를 뗀 이름이다.
StringView EnumName(StringView value) noexcept;

// 값을 통째로 옮긴다(컨테이너는 재귀).
Result<void> CopyValue(JsonWriter& writer, JsonValue value) noexcept;

// UE FGuid `{A,B,C,D}`(int32 넷)를 Guid로 읽는다(DigitsWithHyphens 순서 — Guid{A·B, C·D}). 형식
// 위반은 거짓이다.
bool ReadUnrealGuid(JsonValue value, Guid& out) noexcept;

// UE FGuid `{A,B,C,D}`(int32 넷)를 36자 Guid 문자열로 쓴다(형식 위반은 CorruptData).
Result<void> WriteGuid(JsonWriter& writer, JsonValue value, Allocator& allocator) noexcept;

} // namespace rocks::exchange_settings
