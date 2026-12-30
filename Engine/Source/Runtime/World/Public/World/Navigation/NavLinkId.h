#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

// smart link(사용자 처리 off-mesh link) 표지다(Docs/Design/AiRuntime 10.2절 — UE FNavLinkId).
// navmesh off-mesh 연결의 userId에 그대로 들어가고(Detour 칸이 32비트라 같은 폭이다), 경로 점
// NavPathPoint::customLinkId와 NavigationSystem::CustomLink가 이 값으로 link 객체를 찾는다. 0은
// 없음이다(일반 link의 userId).
//
// 사용 예:
//   const NavLinkId id = NavLinkId::Derive(auxiliaryId, world.GetEntityId(actor));
//   if (id.IsValid()) { ... }
struct ROCKS_WORLD_API NavLinkId {
    uint32 value = 0;

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    friend constexpr bool operator==(NavLinkId left, NavLinkId right) noexcept {
        return left.value == right.value;
    }

    friend constexpr bool operator!=(NavLinkId left, NavLinkId right) noexcept {
        return left.value != right.value;
    }

    friend constexpr bool operator<(NavLinkId left, NavLinkId right) noexcept {
        return left.value < right.value;
    }

    // link 주인의 저장 id(auxiliaryId)와 주인 Actor의 Entity ID로 정한 결정적 id다(UE
    // FNavLinkId::GenerateUniqueId(AuxiliaryId, ActorInstanceGuid)). 같은 두 값이면 실행·기계와
    // 관계없이 같은 값이고(저장 tile의 userId와 맞는다), 레벨 인스턴스·prefab 배치마다 Entity ID가
    // 달라 id도 다르다. 결정적 hash(DeriveGuid)를 32비트로 접고 0이면 1이다.
    static NavLinkId Derive(const Guid& auxiliaryId, const Guid& actorEntityId) noexcept;

    // 0이 아닌 무작위 id다(등록이 id 충돌을 풀 때 — Docs/Design/Navigation 6.11절 ND46). 오류: OS
    // 난수 실패(그 오류).
    static Result<NavLinkId> Generate() noexcept;
};

} // namespace rocks
