#pragma once

#include "ExchangeRigAssembly.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// UE 노드 하나를 Rocks 노드로 만드는 규칙들이다(Docs/Design/UnrealExchange 28.8절). 핀의 수나
// 타입이 노드마다 다르거나 실행 줄을 가르는 노드를 코드로 다룬다.
namespace rocks::exchange_detail {

// type은 구조의 이름이다. 예: "RigVMDispatch_If"
struct ExchangeRigRule {
    StringView type;
    Result<void> (*write)(ExchangeRigAssembly& assembly) noexcept = nullptr;
};

// 이벤트와 흐름 노드다.
Span<const ExchangeRigRule> ExchangeRigFlowRules() noexcept;
// 배열을 만들고 고치고 읽는 노드다.
Span<const ExchangeRigRule> ExchangeRigArrayRules() noexcept;
// 값을 고르고 견주는 노드다.
Span<const ExchangeRigRule> ExchangeRigValueRules() noexcept;

// assembly의 지금 UE 노드에 맞는 규칙을 부른다. 없으면 옮기지 못한 노드로 적는다. 식으로 풀리는
// 노드와 주석은 만들 것이 없다. 오류: 이름과 할당의 오류.
Result<void> WriteExchangeRigNode(ExchangeRigAssembly& assembly) noexcept;

// 함수의 시작, 끝, 함수를 부르는 노드다(ExchangeRigFunctionRules.cpp).
Result<void> WriteExchangeRigFunctionEntry(ExchangeRigAssembly& assembly) noexcept;
Result<void> WriteExchangeRigFunctionReturn(ExchangeRigAssembly& assembly) noexcept;
Result<void> WriteExchangeRigFunctionCall(ExchangeRigAssembly& assembly) noexcept;

// 이름 붙은 이벤트의 이름을 Rocks의 것으로 바꾼다. '/'는 모듈의 경계라 '_'로 바꾼다. 오류: 할당
// 실패.
Result<void> AppendExchangeRigEventName(StringView name, StringBuilderBase& out) noexcept;

} // namespace rocks::exchange_detail
