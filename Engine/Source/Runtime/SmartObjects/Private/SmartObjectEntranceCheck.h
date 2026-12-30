#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ClassDefaultInstance.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <SmartObjects/SmartObjectEntranceRequest.h>
#include <SmartObjects/SmartObjectEntranceResult.h>
#include <SmartObjects/SmartObjectTemplate.h>
#include <SmartObjects/SmartObjectUserCapsule.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>

namespace rocks {

class World;
struct SmartObjectSlotEntrance;
struct SmartObjectSlotValidationParams;
struct SmartObjectTraceParams;

// 입구를 찾는 요청 하나의 준비와 확인이다(UE FSmartObjectValidationContext와
// QueryValidatedSlotEntranceLocationsInternal — Docs/Design/SmartObject 5.4절). 한 번 준비해 자리
// 여럿을 확인한다. 확인하는 동안 World를 바꾸지 않아야 한다.
//
// 사용 예:
//   SmartObjectEntranceCheck check(world, request, allocator);
//   if (auto ready = check.Prepare(owner); !ready) { return ready; }
//   if (auto gathered = check.Gather(slot, place, handle); !gathered) { return gathered; }
//   for (usize index = 0; index < check.CandidateCount(); ++index) {
//       if (auto tested = check.Test(index, result); !tested) { return tested; }
//   }
class SmartObjectEntranceCheck {
public:
    // world와 request는 이 객체보다 오래 살아야 한다.
    SmartObjectEntranceCheck(World& world, const SmartObjectEntranceRequest& request,
                             Allocator& allocator) noexcept
        : world_(world), request_(request), allocator_(allocator), candidates_(allocator) {
    }

    SmartObjectEntranceCheck(const SmartObjectEntranceCheck&) = delete;
    SmartObjectEntranceCheck& operator=(const SmartObjectEntranceCheck&) = delete;

    // filter·nav agent·캡슐·trace 값을 정한다. owner는 Smart Object의 주인 Actor다(비어도 된다).
    // 오류: StaleHandle(user가 World의 Actor가 아니다), InvalidArgument(찾는 위치가 유한하지
    // 않다, filter 클래스나 캡슐을 쓸 수 없다), NotReady(navmesh가 없다), filter를 만들지 못한
    // 오류.
    Result<void> Prepare(ObjectHandle owner) noexcept;

    // 요청이 쓰는 trace를 모두 만들 수 있는지다. 거짓이면 Prepare가 까닭을 로그에 남겼고, 그
    // trace를 쓰는 후보는 막힌 것이 된다. Prepare 뒤에 부른다.
    bool HasUsableTraces() const noexcept;

    // slot의 후보를 확인할 순서로 모은다. place는 자리의 월드 위치다. only의 entrance가 있으면
    // 그 입구만, 자리 자신이면 자리만 본다. nullptr이면 모두다.
    Result<void> Gather(const SmartObjectTemplate::Slot& slot, const Transform& place,
                        SmartObjectSlotHandle handle,
                        const SmartObjectEntranceHandle* only = nullptr) noexcept;

    usize CandidateCount() const noexcept {
        return candidates_.Size();
    }

    // index번째 후보를 확인해 out에 쓴다. 오류: 할당 실패, 내비 질의에 쓸 수 없는 filter 값.
    Result<void> Test(usize index, SmartObjectEntranceResult& out) noexcept;

private:
    // 사용자, Smart Object의 주인, 요청이 준 Actor다.
    static constexpr usize MaxIgnoredActors = 3;

    struct Candidate {
        // 자리 자신이면 nullptr이다.
        const SmartObjectSlotEntrance* entrance = nullptr;
        Vec3d location;
        Rotator<double> rotation;
        double distanceSquared = 0.0;
        // Slot::entrances의 번호이거나 SlotItself다.
        uint32 index = SmartObjectEntranceHandle::SlotItself;
    };

    struct Trace {
        QueryFilter filter;
        QueryParams params;
        // 거짓이면 질의를 만들 수 없다. 막힌 것으로 본다.
        bool usable = false;
    };

    Result<void> ResolveFilter() noexcept;
    Result<void> ResolveCapsule() noexcept;
    Result<void> ResolveNavigation() const noexcept;
    // 충돌을 보는 확인이 하나라도 있는지다.
    bool ChecksTransition() const noexcept {
        return request_.checkTransition || request_.checkEntranceOverlap ||
               request_.checkSlotOverlap;
    }

    void ResolveTrace(const SmartObjectTraceParams& source, Trace& out) const noexcept;
    void Ignore(ObjectHandle actor) noexcept;

    Result<void> AddCandidate(const SmartObjectSlotEntrance* entrance, uint32 index) noexcept;
    bool IsBefore(const Candidate& a, const Candidate& b) const noexcept;

    // 캡슐이 막혔는지다. 캡슐의 발은 foot이고 rotation의 Z가 위다.
    bool IsBlocked(const SmartObjectUserCapsule& capsule, const Vec3d& foot,
                   const Quatd& rotation) const noexcept;
    bool IsSlotBlocked(const SmartObjectTemplate::Slot& slot) const noexcept;
    bool IsTransitionBlocked(const SmartObjectSlotEntrance& entrance) const noexcept;
    // location을 navmesh로 옮긴다. 탐색 범위 안에 없으면 거짓이다.
    Result<bool> Project(NavLocation& location) const noexcept;
    // location을 center 둘레 탐색 범위 안의 바닥으로 옮긴다. 없으면 거짓이다.
    bool DropToGround(const Vec3d& center, Vec3d& location) const noexcept;

    World& world_;
    const SmartObjectEntranceRequest& request_;
    Allocator& allocator_;
    // filterType_이 defaults_보다 오래 산다. params_는 defaults_ 안이다.
    TypeLease filterType_;
    ClassDefaultInstance defaults_;
    const SmartObjectSlotValidationParams* params_ = nullptr;
    // 요청이나 사용자가 정한 것이다. 없으면 hasAgent_가 거짓이고 기본값이다.
    NavAgentProperties agent_;
    bool hasAgent_ = false;
    SmartObjectUserCapsule capsule_;
    ObjectHandle ignored_[MaxIgnoredActors];
    usize ignoredCount_ = 0;
    Trace ground_;
    Trace transition_;

    // Gather가 정한 자리 하나의 값이다.
    Array<Candidate> candidates_;
    Transform place_;
    SmartObjectSlotHandle handle_;
    bool slotBlocked_ = false;
};

} // namespace rocks
