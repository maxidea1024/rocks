#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;
struct PlumePortCopySource;
struct PlumePortCopyTarget;

// 포트 객체 source의 설정을 destination으로 복사한다(Docs/Design/Plume/09-DataPorts/
// 09.9-Pu8cPortCook.ko.md 9.9.5절, UE CopyDataInterface의 CopyTo). 두 객체는 같은 class여야 한다
// (하위 class도 아니다). source는 읽기, destination은 쓰기로 빌린 뒤 class의 CopyToInternal을
// 부르고, 끝에 source.Equals(destination)을 확인한다. 쿠킹 사본(PlumeMakePortObjects)과 편집기가
// 쓴다.
//
// 사용 예:
//   auto copy = registry.NewObject<PlumeDataPort>(access, portClass, outer, "PlumePort_0");
//   if (auto copied = PlumeCopyPort(registry, access, original, copy.Value().Handle()); !copied) {
//       return copied;
//   }
//
// 오류: source와 destination이 같은 객체 InvalidArgument, class가 다름 TypeMismatch(포트가 아닌
// 객체도), AcquireType·Resolve 오류(StaleHandle·Destroyed·WrongThread 등), CopyToInternal 오류
// (OutOfMemory·SetReference 오류 등), 복사 뒤 Equals가 거짓 Unsupported(그 class의
// CopyToInternal이 칸을 빠뜨림 — 조용히 값을 잃지 않는다). 실패해도 destination에 쓴 칸은
// 되돌리지 않는다(호출자가 버린다). 실패는 모두 LogPlume에 "Plume port copy failed: {Cause}
// ({Error})" 한 줄을 남긴다.
// 스레드: registry 소유 스레드다.
ROCKS_PLUME_API Result<void> PlumeCopyPort(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, ObjectHandle source,
                                           ObjectHandle destination) noexcept;

// 다른 Registry일 수 있는 두 객체 사이 복사다(9.10.7절 — 규칙·오류·로그는 위와 같다). 위 함수는
// 이것을 같은 Registry로 부른다. class 대조는 두 객체 타입의 TypeId다(같은 TypeRegistry를 쓰는
// Registry끼리만 같다). 같은 객체 검사는 Registry와 handle이 모두 같을 때다. 참조 칸이 있는 포트
// class를 다른 Registry로 복사할 때 참조를 어떻게 옮길지는 그 class의 CopyToInternal이 정한다(지금
// 엔진·시험 포트에는 참조 칸이 없다).
//
// 사용 예:
//   const PlumePortCopySource from{assets, assets.OwnerAccess(), systemPort};
//   const PlumePortCopyTarget to{world.Objects(), world.Access(), copy, nullptr};
//   if (auto copied = PlumeCopyPort(from, to); !copied) {
//       return copied;
//   }
//
// 스레드: 두 Registry의 소유 스레드다.
ROCKS_PLUME_API Result<void> PlumeCopyPort(const PlumePortCopySource& source,
                                           const PlumePortCopyTarget& target) noexcept;

} // namespace rocks
