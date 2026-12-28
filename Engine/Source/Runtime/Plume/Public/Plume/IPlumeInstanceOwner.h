#pragma once

#include <Base/Types.h>

namespace rocks {

// 시스템 인스턴스를 가진 바깥(World 효과 등)이다(Docs/Design/Plume/09-DataPorts/
// 09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절 — UE FNiagaraSystemInstance::GetWorld·
// GetAttachComponent의 출처, PUD325). Plume은 내용을 모른다. 바깥 모듈의 포트가 Kind로 확인한 뒤
// 자기 타입으로 내려 읽는다. 인스턴스는 PlumeInstanceSimSettings::owner·ownerTag로 받는다.
//
// 사용 예(바깥 모듈):
//   const IPlumeInstanceOwner* owner = instance.Owner();
//   if (owner != nullptr && owner->Kind() == MyOwnerKind) {
//       auto* mine = static_cast<const MyOwner*>(owner);
//   }
//
// 수명: 이 소유자를 넣은 인스턴스보다 오래 살아야 한다.
// 스레드: 묶음 소유 스레드에서만 읽는다.
// 내보내지 않는다: 모든 멤버가 헤더 안 정의라 Plume 라이브러리가 낼 몸체가 없다(내보내면 모듈
// 빌드의 사용 쪽이 가져올 생성자·소멸자를 찾지 못한다 — IAbilityCueSink와 같다).
class IPlumeInstanceOwner {
public:
    virtual ~IPlumeInstanceOwner() noexcept = default;

    // 바깥 종류의 key다. 바깥 모듈의 정적 상수 주소를 돌려준다. 상수 내용은 그 모듈·타입에만 있는
    // 문자열로 한다(예: "rocks::PlumeWorldSubsystem") — 같은 값의 읽기 전용 데이터는 링커가 합칠 수
    // 있어(/OPT:ICF 등) 0 같은 흔한 값이면 다른 종류와 주소가 같아질 수 있다.
    virtual const void* Kind() const noexcept = 0;
};

} // namespace rocks
