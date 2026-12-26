#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 포트 복사(PlumeDataPort::CopyToInternal)의 대상 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.9-Pu8cPortCook.ko.md 9.9.5절). 객체 참조 칸은 대입할 수 없어(ObjectRef) 이 문맥으로
// registry.SetReference(access, destination, field, 대상)을 부른다.
// - registry·access: 복사를 부른 Registry와 접근 문맥이다.
// - destination: 복사 대상 객체 handle이다(쓰기 Borrow가 잡혀 있다).
//
// 사용 예(CopyToInternal 안):
//   auto& out = static_cast<MyPort&>(destination);
//   out.scale = scale;
//   return target.registry.SetReference(target.access, target.destination, out.mesh,
//   mesh.Handle());
//
// 수명: PlumeCopyPort 호출 동안만 유효하다(보관하지 않는다).
struct PlumePortCopyTarget {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle destination;
};

} // namespace rocks
