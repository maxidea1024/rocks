#pragma once

#include <Core/Function.h>
#include <Plume/PlumePortCallContext.h>

namespace rocks {

// 미룬 호출 하나다(UE FNiagaraWorldManager::EnqueueGlobalDeferredCallback의 함수 — Docs/Design/
// Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.5절). 잡은 값만 쓴다(인스턴스·묶음을
// 가리키지 않는다 — 인스턴스가 끝나거나 지워져도 그대로 부를 수 있다).
//
// 사용 예:
//   auto made = Function<void(const PlumePortCallContext&)>::TryCreate(
//       allocator, [value](const PlumePortCallContext& context) noexcept { ... });
//
// 수명: 이동 전용이다. 잡은 값의 allocator는 호출보다 오래 살아야 한다.
struct PlumePortDeferredCall {
    Function<void(const PlumePortCallContext&)> call;
};

} // namespace rocks
