// Jolt 장면의 접촉 알림이다: step 안에서 접촉을 모으고, step 뒤에 UE 규칙대로 부딪힘으로 바꾼다.
#include "JoltPhysicsScene.h"
#include "JoltConversions.h"
#include "JoltPhysicsSceneSupport.h"
#include "PhysicsLog.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Sync.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
// clang-format on

namespace rocks::physics {

namespace {

// CCD(LinearCast) body인지다 — 추정 충격량은 CCD로만 닿은 쌍에만 쓰인다(6.4절).
bool UsesLinearCast(const JPH::Body& body) noexcept {
    return !body.IsStatic() && body.GetMotionPropertiesUnchecked()->GetMotionQuality() ==
                                   JPH::EMotionQuality::LinearCast;
}

// Jolt 벡터 둘의 사전식 비교다(-1·0·1).
int CompareVectors(JPH::Vec3Arg a, JPH::Vec3Arg b) noexcept {
    for (int axis = 0; axis < 3; ++axis) {
        if (a[axis] != b[axis]) {
            return a[axis] < b[axis] ? -1 : 1;
        }
    }

    return 0;
}

// probe 참여 표지가 있는 body인지다(그 접촉은 반작용이 없다 — 6.4절). compound 층은 잎 단계에서
// 본다(7.1.24절).
bool IsProbeBody(const JPH::Body& body) noexcept {
    const JPH::ObjectLayer layer = body.GetObjectLayer();
    return !IsCompoundLayer(layer) &&
           (ObjectLayerParticipation(layer) & LayerParticipationProbe) != 0;
}

// 접촉 정렬 순서다(7.1.12절): 칸 번호가 작은 쪽·큰 쪽, 하위 형상 ID 둘, 깊이, 접촉점 좌표, 법선,
// 추정 충격량(값이 모두 같으면 어느 쪽이 먼저여도 결과가 같다).
template <class Notice>
bool ContactNoticeBefore(const Notice& a, const Notice& b) noexcept {
    const uint32 a1 = UserDataIndex(a.userData1);
    const uint32 a2 = UserDataIndex(a.userData2);
    const uint32 b1 = UserDataIndex(b.userData1);
    const uint32 b2 = UserDataIndex(b.userData2);
    const uint32 aLow = a1 < a2 ? a1 : a2;
    const uint32 bLow = b1 < b2 ? b1 : b2;
    if (aLow != bLow) {
        return aLow < bLow;
    }

    const uint32 aHigh = a1 < a2 ? a2 : a1;
    const uint32 bHigh = b1 < b2 ? b2 : b1;
    if (aHigh != bHigh) {
        return aHigh < bHigh;
    }

    // 같은 body 쌍 안에서는 부분 쌍 순이다(결정적 — 묶음의 첫 통지가 hit 컴포넌트를 정한다,
    // 7.1.22절).
    if (a.part1 != b.part1) {
        return a.part1 < b.part1;
    }

    if (a.part2 != b.part2) {
        return a.part2 < b.part2;
    }

    if (a.subShape1.GetValue() != b.subShape1.GetValue()) {
        return a.subShape1.GetValue() < b.subShape1.GetValue();
    }

    if (a.subShape2.GetValue() != b.subShape2.GetValue()) {
        return a.subShape2.GetValue() < b.subShape2.GetValue();
    }

    if (a.depth != b.depth) {
        return a.depth < b.depth;
    }

    for (int axis = 0; axis < 3; ++axis) {
        if (a.point[axis] != b.point[axis]) {
            return a.point[axis] < b.point[axis];
        }
    }

    if (const int normal = CompareVectors(a.normal, b.normal); normal != 0) {
        return normal < 0;
    }

    return CompareVectors(a.estimatedImpulse, b.estimatedImpulse) < 0;
}

} // namespace

void JoltPhysicsScene::SetBodyNotifyContacts(PhysicsBodyHandle body, bool notify) noexcept {
    AssertNotStepping();
    if (FindSlot(body) == nullptr) {
        return;
    }

    // 루트 부분 표지를 바꾸고 칸 표지(부분 합)를 다시 만든다(7.1.24절).
    BodySlot& slot = slots_[body.index];
    slot.parts[0].notifyContacts = notify;
    RefreshPartLayers(slot);
}

bool JoltPhysicsScene::WantsContacts(JPH::uint64 userData) const noexcept {
    const BodySlot* slot =
        FindSlot(PhysicsBodyHandle{UserDataIndex(userData), UserDataGeneration(userData)});
    return slot != nullptr && slot->notifyContacts;
}

void JoltPhysicsScene::ContactCollector::OnContactAdded(const JPH::Body& body1,
                                                        const JPH::Body& body2,
                                                        const JPH::ContactManifold& manifold,
                                                        JPH::ContactSettings& settings) {
    Record(body1, body2, manifold, settings);
}

void JoltPhysicsScene::ContactCollector::OnContactPersisted(const JPH::Body& body1,
                                                            const JPH::Body& body2,
                                                            const JPH::ContactManifold& manifold,
                                                            JPH::ContactSettings& settings) {
    Record(body1, body2, manifold, settings);
}

void JoltPhysicsScene::ContactCollector::Record(const JPH::Body& body1, const JPH::Body& body2,
                                                const JPH::ContactManifold& manifold,
                                                JPH::ContactSettings& settings) noexcept {
    // 부분 물리 재질로 마찰·반발을 다시 결합한다(7.1.31절 PH7a1 — Jolt 결합 함수는 재질 결합
    // 방식을 볼 수 없다).
    scene_.CombineContactMaterials(scene_.ContactMaterial(body1, manifold.mSubShapeID1),
                                   scene_.ContactMaterial(body2, manifold.mSubShapeID2), settings);
    // probe는 접촉 데이터만 내고 밀어내지 않는다(Jolt는 콜백마다 설정을 새로 채운다 — 6.4절).
    // 원소의 실효 probe(body 값과 교집합 — 7.1.21절)도 같다.
    const bool probe = IsProbeBody(body1) || IsProbeBody(body2) ||
                       scene_.IsProbeElement(body1, manifold.mSubShapeID1) ||
                       scene_.IsProbeElement(body2, manifold.mSubShapeID2);
    if (probe) {
        settings.mIsSensor = true;
    }

    if (manifold.mRelativeContactPointsOn1.empty() ||
        (!scene_.WantsContacts(body1.GetUserData()) &&
         !scene_.WantsContacts(body2.GetUserData()))) {
        return;
    }

    // probe 접촉은 실제로 겹친 것만 낸다: Jolt manifold는 speculative 거리 안의 떨어진 접촉도
    // 주지만 UE는 probe를 거리 0으로 다시 검출한다(Chaos DetectProbeCollisions).
    if (probe && manifold.mPenetrationDepth < 0.0f) {
        return;
    }

    ContactNotice notice;
    notice.userData1 = body1.GetUserData();
    notice.userData2 = body2.GetUserData();
    notice.subShape1 = manifold.mSubShapeID1;
    notice.subShape2 = manifold.mSubShapeID2;
    notice.part1 = ContactPart(body1, manifold.mSubShapeID1);
    notice.part2 = ContactPart(body2, manifold.mSubShapeID2);
    // 두 표면의 첫 점 가운데다(UE Chaos 접촉 위치 — 두 형상 접촉점의 평균).
    notice.point = manifold.mBaseOffset + 0.5f * (manifold.mRelativeContactPointsOn1[0] +
                                                  manifold.mRelativeContactPointsOn2[0]);
    notice.normal = manifold.mWorldSpaceNormal;
    notice.depth = manifold.mPenetrationDepth;
    notice.probe = probe;
    if (!probe && (UsesLinearCast(body1) || UsesLinearCast(body2))) {
        // CCD로만 닿은 쌍은 solver 충격량이 없어 이 추정값을 쓴다(6.4절 — 알림 접촉마다 속도 반복을
        // 돌지 않게 CCD body가 낀 접촉만 계산한다). 콜백의 속도는 해 풀기 전 값이다
        // (ContactListener.h:104-106).
        const JPH::PhysicsSettings& physics = scene_.system_.GetPhysicsSettings();
        JPH::CollisionEstimationResult estimate;
        JPH::EstimateCollisionResponse(body1, body2, manifold, estimate, settings,
                                       physics.mMinVelocityForRestitution,
                                       physics.mNumVelocitySteps);
        float total = 0.0f;
        for (float impulse : estimate.mContactImpulse) {
            total += impulse;
        }

        notice.estimatedImpulse = total * manifold.mWorldSpaceNormal;
    }

    platform::LockGuard lock(mutex_);
    // 할당하지 않는다(클래스 설명) — 용량이 모자라면 세기만 한다.
    if (notices_.Size() < notices_.Capacity()) {
        (void)notices_.TryPushBack(notice);
    } else {
        ++dropped_;
    }
}

Result<void> JoltPhysicsScene::ContactCollector::Reserve(usize capacity) noexcept {
    platform::LockGuard lock(mutex_);
    return notices_.TryReserve(capacity);
}

uint64 JoltPhysicsScene::ContactCollector::TakeDropped() noexcept {
    platform::LockGuard lock(mutex_);
    const uint64 dropped = dropped_;
    dropped_ = 0;
    return dropped;
}

void JoltPhysicsScene::CollectContactHits() noexcept {
    Array<ContactNotice>& notices = contacts_.Notices();
    const uint64 dropped = contacts_.TakeDropped();
    lastContactNotices_ = notices.Size() + static_cast<usize>(dropped);
    if (dropped != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} lost {Count} contact notices; some contact hits were "
                     "not reported",
                     steps_, dropped);
    }

    if (notices.IsEmpty()) {
        // 통지가 없어도 장부의 끝을 판정한다(5.4.1절 PH10).
        UpdateContactPairs(dropped != 0);
        return;
    }

    algo::Sort(notices.View(), [](const ContactNotice& a, const ContactNotice& b) noexcept {
        return ContactNoticeBefore(a, b);
    });
    usize begin = 0;
    while (begin < notices.Size()) {
        usize end = begin + 1;
        while (end < notices.Size() && notices[end].userData1 == notices[begin].userData1 &&
               notices[end].userData2 == notices[begin].userData2) {
            ++end;
        }

        EmitContactPair(Span<ContactNotice>(notices.Data() + begin, end - begin));
        begin = end;
    }

    // 쌍 장부는 통지를 가리키므로 비우기 전에 갱신한다.
    UpdateContactPairs(dropped != 0);
    notices.Clear();
    if (lostContactHits_ != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} could not store {Count} contact hits (out of memory)",
                     steps_, lostContactHits_);
        lostContactHits_ = 0;
    }
}

void JoltPhysicsScene::RecordStepStartVelocities() noexcept {
    system_.GetActiveBodies(JPH::EBodyType::RigidBody, activeBodies_);
    const JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    for (const JPH::BodyID& id : activeBodies_) {
        const JPH::uint64 userData = bodies.GetUserData(id);
        const PhysicsBodyHandle handle{UserDataIndex(userData), UserDataGeneration(userData)};
        if (FindSlot(handle) == nullptr || slots_[handle.index].motion != BodyMotion::Dynamic) {
            continue;
        }

        BodySlot& slot = slots_[handle.index];
        slot.stepStartVelocity = bodies.GetLinearVelocity(id);
        slot.stepStartStamp = steps_ + 1;
    }
}

bool JoltPhysicsScene::IsVelocityChangeUnderThreshold(const BodySlot& slot) const noexcept {
    // Dynamic만 본다(UE도 rigid 입자의 V − PreV만 계산한다). step 시작에 잠들어 있었으면 0에서
    // 시작한다.
    if (slot.motion != BodyMotion::Dynamic) {
        return true;
    }

    const JPH::Vec3 before =
        slot.stepStartStamp == steps_ + 1 ? slot.stepStartVelocity : JPH::Vec3::sZero();
    const Vec3d change = FromJoltLinearVelocity(
        system_.GetBodyInterfaceNoLock().GetLinearVelocity(slot.body) - before);
    // UE FVector::IsNearlyZero(threshold)(cm/s, 성분마다)다.
    const double threshold = minDeltaVelocityForHitEvents_;
    return math::Abs(change.x) <= threshold && math::Abs(change.y) <= threshold &&
           math::Abs(change.z) <= threshold;
}

void JoltPhysicsScene::EmitContactPair(Span<ContactNotice> group) noexcept {
    const ContactNotice& first = group[0];
    const PhysicsBodyHandle handle1{UserDataIndex(first.userData1),
                                    UserDataGeneration(first.userData1)};
    const PhysicsBodyHandle handle2{UserDataIndex(first.userData2),
                                    UserDataGeneration(first.userData2)};
    const BodySlot* slot1 = FindSlot(handle1);
    const BodySlot* slot2 = FindSlot(handle2);
    if (slot1 == nullptr || slot2 == nullptr) {
        return;
    }

    bool solid = false;
    JPH::Vec3 estimated = JPH::Vec3::sZero();
    for (const ContactNotice& notice : group) {
        solid = solid || !notice.probe;
        estimated += notice.estimatedImpulse;
    }

    // body 2가 받은 쌍 충격량이다: solver 값(CCD로만 닿았으면 추정값 — 6.4절). probe 접촉만이면
    // 없다.
    JPH::Vec3 impulse = JPH::Vec3::sZero();
    if (solid) {
        JPH::Vec3 applied = JPH::Vec3::sZero();
        JPH::uint appliedPoints = 0;
        const bool solved =
            system_.GetAppliedContactImpulse(slot1->body, slot2->body, applied, appliedPoints);
        impulse = solved && appliedPoints != 0 ? applied : estimated;
    }

    // 통지마다 그 하위 형상 쌍(Jolt manifold — UE 형상 쌍 constraint) 충격량이다: 같은 규칙으로
    // solver 값, 없으면(CCD로만 닿음) 그 통지의 추정값. 통지의 body·하위 형상 순서가 Jolt 캐시
    // key 순서다(listener가 받은 그대로).
    for (ContactNotice& notice : group) {
        if (notice.probe) {
            continue;
        }

        const JPH::SubShapeIDPair key(slot1->body, notice.subShape1, slot2->body, notice.subShape2);
        JPH::Vec3 applied = JPH::Vec3::sZero();
        JPH::uint appliedPoints = 0;
        const bool solved = system_.GetAppliedManifoldImpulse(key, applied, appliedPoints);
        notice.impulse = solved && appliedPoints != 0 ? applied : notice.estimatedImpulse;
    }

    const bool underThreshold = minDeltaVelocityForHitEvents_ > 0.0 &&
                                IsVelocityChangeUnderThreshold(*slot1) &&
                                IsVelocityChangeUnderThreshold(*slot2);
    // hit는 받는 쪽마다 하나이고, 받는 쪽 부분이 알림 표지를 켜고 실제로 민(하위 형상 쌍 충격량이
    // 0이 아니거나 probe) 첫 통지(정렬 순 — 부분 쌍 순)로 정한다(UE
    // GetPendingCollisionForContactPair·GetBodyInstanceFromProxyAndShape — 형상 filter data의 알림
    // bit, PhysScene_Chaos.cpp:1065·1110-1114, 충격량 0인 형상 쌍은 EventDefaults.cpp:173이
    // 거른다, 7.1.22·7.1.24절). sign은 Jolt 법선·충격량(body 2 기준)을 받는 쪽 기준으로 바꾼다
    // (body 1이면 −1).
    auto emit = [&](bool receiverIsFirst) noexcept {
        const BodySlot& meSlot = receiverIsFirst ? *slot1 : *slot2;
        const BodySlot& otherSlot = receiverIsFirst ? *slot2 : *slot1;
        const ContactNotice* chosen = nullptr;
        for (const ContactNotice& notice : group) {
            const uint32 mePart = receiverIsFirst ? notice.part1 : notice.part2;
            if (PartOf(meSlot, mePart).notifyContacts && notice.Pushes()) {
                chosen = &notice;
                break;
            }
        }

        if (chosen == nullptr) {
            return;
        }

        // probe는 반작용이 없어 충격량 0이고 속도 변화로 거르지 않는다.
        if (!chosen->probe && underThreshold) {
            return;
        }

        PhysicsContactHit hit;
        FillContactHit(meSlot, otherSlot, receiverIsFirst, *chosen, impulse, hit);

        if (!contactHits_.TryPushBack(hit)) {
            ++lostContactHits_;
        }
    };

    // 칸 번호가 작은 쪽 먼저다.
    if (handle1.index < handle2.index) {
        emit(true);
        emit(false);
    } else {
        emit(false);
        emit(true);
    }

    // 접촉 쌍 시작·끝(5.4.1절 PH10)이 쓸 컴포넌트 쌍이다.
    RecordContactTouches(group, *slot1, *slot2, impulse);
}

void JoltPhysicsScene::FillContactHit(const BodySlot& meSlot, const BodySlot& otherSlot,
                                      bool receiverIsFirst, const ContactNotice& notice,
                                      const JPH::Vec3& impulse, PhysicsContactHit& hit) noexcept {
    const float sign = receiverIsFirst ? -1.0f : 1.0f;
    const BodyPart& me = PartOf(meSlot, receiverIsFirst ? notice.part1 : notice.part2);
    const BodyPart& other = PartOf(otherSlot, receiverIsFirst ? notice.part2 : notice.part1);
    hit.myComponent = me.component;
    hit.myActor = me.actor;
    hit.otherComponent = other.component;
    hit.otherActor = other.actor;
    hit.normalImpulse = notice.probe ? Vec3d::Zero() : FromJoltLinearImpulse(sign * impulse);
    hit.hit.location = FromJoltPosition(notice.point);
    hit.hit.impactPoint = hit.hit.location;
    hit.hit.normal = FromJoltNormal(sign * notice.normal);
    hit.hit.impactNormal = hit.hit.normal;
    hit.hit.penetrationDepth = math::Max(FromJoltLength(notice.depth), 0.0);
    hit.hit.blockingHit = true;
    hit.hit.component = other.component;
    hit.hit.actor = other.actor;
    hit.hit.item = other.bodyIndex;
    hit.hit.boneName = other.boneName;
    hit.hit.myItem = me.bodyIndex;
    hit.hit.myBoneName = me.boneName;
    // 재질: hit는 상대 쪽, self는 my 쪽이다(UE NotifyHit — 7.1.32절 PH7b3).
    {
        // step 밖(게임 스레드)이라 잠그지 않고 읽는다(같은 우선순위 잠금 둘은 Jolt assert).
        JPH::BodyLockRead meLock(system_.GetBodyLockInterfaceNoLock(), meSlot.body);
        JPH::BodyLockRead otherLock(system_.GetBodyLockInterfaceNoLock(), otherSlot.body);
        if (meLock.Succeeded() && otherLock.Succeeded()) {
            const BodyMaterial& mine =
                PartMaterialAt(me, *meLock.GetBody().GetShape(),
                               receiverIsFirst ? notice.subShape1 : notice.subShape2);
            const BodyMaterial& theirs =
                PartMaterialAt(other, *otherLock.GetBody().GetShape(),
                               receiverIsFirst ? notice.subShape2 : notice.subShape1);
            hit.hit.physicalMaterial = theirs.source;
            hit.hit.surfaceType = theirs.surfaceType;
            hit.hit.friction = theirs.friction;
            hit.hit.restitution = theirs.restitution;
            hit.selfPhysicalMaterial = mine.source;
            hit.selfSurfaceType = mine.surfaceType;
        }
    }
}

Span<const PhysicsContactHit> JoltPhysicsScene::TakeContactHits() noexcept {
    AssertNotStepping();
    // 두 버퍼를 바꿔 쥐어 쌓는 쪽이 지난 프레임 용량을 다시 쓴다.
    Array<PhysicsContactHit> previous = Move(takenContactHits_);
    takenContactHits_ = Move(contactHits_);
    contactHits_ = Move(previous);
    contactHits_.Clear();
    return takenContactHits_.View();
}

} // namespace rocks::physics
