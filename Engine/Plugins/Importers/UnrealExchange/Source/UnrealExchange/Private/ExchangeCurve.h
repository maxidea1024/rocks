#pragma once

#include <Core/Text/Json.h>
#include <Curves/TangentCurve.h>

// 교환 커브 객체 읽기다(Docs/Design/UnrealExchange 7.1절 2번). 클립 커브와 CurveFloat가 같이 쓴다.
// UnrealExchange 모듈 안에서만 쓴다.
namespace rocks::exchange_detail {

// 커브 객체의 칸 이름이다.
enum class ExchangeCurveNames : uint8 {
    // 교환 형식이 정한 이름이다. 예: "keys", "interpMode"
    Exchange,
    // 구조 덤프의 UE 프로퍼티 이름이다. 예: "Keys", "InterpMode"
    Dumped
};

// UE FRichCurve 객체({ "keys", "preInfinityExtrap", "postInfinityExtrap", "defaultValue" })를 out에
// 쓴다. RCTM_SmartAuto는 Auto로 본다. allocator는 읽는 동안만 쓴다. 오류: 형식 위반과 키 규칙 위반
// CorruptData(out은 바뀌었을 수 있다), 할당 실패 OutOfMemory.
Result<void> ReadExchangeCurve(JsonValue object, Allocator& allocator, TangentCurve& out,
                               ExchangeCurveNames names = ExchangeCurveNames::Exchange) noexcept;

} // namespace rocks::exchange_detail
