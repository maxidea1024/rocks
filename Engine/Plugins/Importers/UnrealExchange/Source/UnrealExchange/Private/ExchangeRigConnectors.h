#pragma once

#include "ExchangeRigContext.h"

#include <Base/Compiler.h>
#include <ControlRig/ControlRigConnector.h>

namespace rocks::exchange_detail {

// 모듈 rig의 커넥터 요소를 읽는다(Docs/Design/UnrealExchange 28.12절).
//
//   ExchangeRigConnectors connectors(context, out);
//   for (각 커넥터 요소) { connectors.Read(element, text, name); }
//   connectors.Finish();
class ExchangeRigConnectors {
public:
    ExchangeRigConnectors(ExchangeRigContext& context, Array<ControlRigConnector>& out) noexcept
        : context_(context), out_(out) {
    }

    // text는 문서 안의 이름이고 name은 Rocks의 이름이다. 둘째 기본 커넥터는 보조로 바꾸고 알린다.
    // 오류: 형식이 틀림 CorruptBundle / CorruptData, OutOfMemory.
    Result<void> Read(JsonValue element, StringView text, Name name) noexcept;

    // 기본 커넥터가 없으면 모듈로 쓸 수 없으므로 커넥터를 모두 빼고 알린다.
    Result<void> Finish(StringView rigType) noexcept;

private:
#if ROCKS_WITH_EDITOR_DATA
    // 규칙 하나와 그 안의 것을 out 뒤에 더한다. parent는 이것을 담은 묶음의 번호다. 옮길 수 없는
    // 규칙은 빼고 알린다. 안이 모두 빠진 묶음도 뺀다.
    Result<void> ReadRule(JsonValue rule, StringView text, int32 parent, uint32 depth,
                          Array<ControlRigConnectorRule>& out) noexcept;
    // 거짓이면 Rocks에 없는 규칙이다. 묶음이 아닌 것만 읽는다.
    Result<bool> ReadCondition(JsonValue properties, StringView type, StringView text,
                               ControlRigConnectorRule& out) noexcept;
#endif

    ExchangeRigContext& context_;
    Array<ControlRigConnector>& out_;
    bool hasPrimary_ = false;
};

} // namespace rocks::exchange_detail
