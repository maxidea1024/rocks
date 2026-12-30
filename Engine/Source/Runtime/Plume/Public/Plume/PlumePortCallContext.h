#pragma once

namespace rocks {

class ObjectRegistry;
class PlumePortDeferredCalls;

// 포트가 무리 tick 밖으로 미룬 호출을 부를 때의 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.15-Pu8f4ExportPort.ko.md 9.15.5절).
// - objects: 호출을 부르는 World의 Registry(null이면 호출 본문이 Fatal — 호출자 계약).
// - calls: 호출을 꺼낸 보관함(경고 한 번 표를 쓴다 — null이면 경고 한 번 판정 없이 늘 경고한다).
//
// 사용 예:
//   const PlumePortCallContext context{&world.Objects(), &host.DeferredCalls()};
//   for (PlumePortDeferredCall& entry : taken) {
//       entry.call(context);
//   }
//
// 수명: 값 타입이고 호출 동안만 유효하다.
struct PlumePortCallContext {
    ObjectRegistry* objects = nullptr;
    PlumePortDeferredCalls* calls = nullptr;
};

} // namespace rocks
