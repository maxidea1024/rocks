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
// - sourceRegistry: 원본 객체의 Registry다. PlumeCopyPort가 CopyToInternal을 부르기 전에
//   채운다(부르는 쪽은 비워 둔다 — 값을 넣어도 덮는다). 참조 칸이 있는 class는 이것이 registry와
//   다르면 비지 않은 참조를 Unsupported로 거절한다(원본 handle은 대상 Registry에서 뜻이 없다 —
//   09.14-Pu8f3RendererInfoPorts.ko.md 9.14.1절).
//
// 사용 예(CopyToInternal 안 — 참조 칸 mesh):
//   auto& out = static_cast<MyPort&>(destination);
//   out.scale = scale;
//   if (!mesh.Handle().IsNull() && target.sourceRegistry != &target.registry) {
//       return Result<void>::Failure(target.sourceRegistry == nullptr ? ErrorCode::InvalidArgument
//                                                                     : ErrorCode::Unsupported);
//   }
//   return target.registry.SetReference(target.access, target.destination, out.mesh,
//                                       mesh.Handle());
//
// 수명: PlumeCopyPort 호출 동안만 유효하다(보관하지 않는다).
struct PlumePortCopyTarget {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle destination;
    const ObjectRegistry* sourceRegistry = nullptr;
};

} // namespace rocks
