#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

// 포트 복사(PlumeCopyPort)의 원본 문맥이다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.7절 — 두 Registry 사이 복사). 원본과 대상이 다른 Registry일 수
// 있다(효과 컴포넌트의 User 포트 override는 에셋 Registry의 시스템 기본 객체를 World Registry로
// 복사한다).
// - registry·access: 원본 객체를 읽을 Registry와 접근 문맥이다.
// - object: 원본 포트 객체 handle이다.
//
// 사용 예:
//   const PlumePortCopySource source{assets, assets.OwnerAccess(), systemPort};
//   const PlumePortCopyTarget target{world.Objects(), world.Access(), copy, nullptr};
//   if (auto copied = PlumeCopyPort(source, target); !copied) {
//       return copied;
//   }
//
// 수명: PlumeCopyPort 호출 동안만 유효하다(보관하지 않는다).
struct PlumePortCopySource {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    ObjectHandle object;
};

} // namespace rocks
