#pragma once

#include "ExchangeRigGraphSource.h"

#include <Core/Text/StringView.h>

// UE rig 노드의 종류를 이름으로 가리는 함수들이다(Docs/Design/UnrealExchange 28.8절).
namespace rocks::exchange_detail {

inline constexpr StringView ExchangeRigCompletedPin = "Completed";

// 구조의 이름이다. 앞의 패키지는 뺀다. 예: "/Script/RigVM.RigVMDispatch_If"는 "RigVMDispatch_If"
StringView ExchangeRigTypeName(const ExchangeRigSourceNode& node) noexcept;

// UE가 스스로 부르는 이벤트의 Rocks 노드다. 그런 이벤트가 아니면 비어 있다.
StringView FindExchangeRigEvent(StringView typeName) noexcept;

// 실행 줄이 시작하는 노드인지다. 이름 붙은 이벤트도 그렇다.
bool IsExchangeRigEvent(const ExchangeRigSourceNode& node) noexcept;

// 몸통을 되풀이하는 노드인지다. 몸통은 Completed가 아닌 실행 출력이다.
bool IsExchangeRigLoop(const ExchangeRigSourceNode& node) noexcept;

} // namespace rocks::exchange_detail
