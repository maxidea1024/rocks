#pragma once

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 포트 객체에서 실행 객체를 만들 때의 읽기 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.2절 — PlumeDataPort::MakeRuntime). 객체 참조 칸을 따라가야 하는
// 포트(PU8g 메시 포트)가 쓴다. 값 칸만 있는 포트는 보지 않는다.
// - registry·access: 포트 객체를 빌려 읽은 Registry와 그 접근 문맥. 시험·도구가 객체 없이 실행
//   객체를 만들 때는 둘 다 null일 수 있다(참조를 따라가야 하는 포트는 이때 InvalidArgument).
//
// 사용 예:
//   PlumePortRuntimeSource source;
//   source.registry = &registry;
//   source.access = &access;
//   auto runtime = port.MakeRuntime(source);
//
// 수명: 값 타입이고 MakeRuntime 동안만 유효하다.
struct PlumePortRuntimeSource {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
};

} // namespace rocks
