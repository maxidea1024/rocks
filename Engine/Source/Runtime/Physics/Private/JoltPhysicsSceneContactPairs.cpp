// Jolt 장면의 접촉 쌍 장부다(Docs/Design/PhysicsModule 5.4.1절 PH10 — Rocks 확장, Sparks
// CollisionEnter·CollisionExit). 컴포넌트 쌍마다 시작·끝을 한 번씩 낸다. Jolt는 잠든 body의 접촉을
// 지우고 더 알리지 않으므로(ContactListener.h:103-104) OnContactRemoved 대신 step 통지와 장부를
// 견주어 끝을 정한다.
#include "JoltPhysicsScene.h"

#include "PhysicsLog.h"

#include <Core/Algorithms.h>

// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyInterface.h>
// clang-format on

namespace rocks::physics {

namespace {

// 장부 키(컴포넌트 handle 둘 — 작은 쪽이 A) 비교다.
template <typename Left, typename Right>
int ComparePairKey(const Left& left, const Right& right) noexcept {
    if (ObjectHandleLess(left.componentA, right.componentA)) {
        return -1;
    }

    if (ObjectHandleLess(right.componentA, left.componentA)) {
        return 1;
    }

    if (ObjectHandleLess(left.componentB, right.componentB)) {
        return -1;
    }

    if (ObjectHandleLess(right.componentB, left.componentB)) {
        return 1;
    }

    return 0;
}

} // namespace

void JoltPhysicsScene::RecordContactTouches(Span<const ContactNotice> group, const BodySlot& slot1,
                                            const BodySlot& slot2,
                                            const JPH::Vec3& impulse) noexcept {
    const ContactNotice& first = group[0];
    const PhysicsBodyHandle handle1{UserDataIndex(first.userData1),
                                    UserDataGeneration(first.userData1)};
    const PhysicsBodyHandle handle2{UserDataIndex(first.userData2),
                                    UserDataGeneration(first.userData2)};
    for (const ContactNotice& notice : group) {
        const BodyPart& part1 = PartOf(slot1, notice.part1);
        const BodyPart& part2 = PartOf(slot2, notice.part2);
        // 같은 컴포넌트끼리(skeletal body 사이 등)는 쌍이 아니다. 어느 쪽도 알림을 켜지 않았으면
        // 받을 쪽이 없다.
        if (part1.component == part2.component ||
            (!part1.notifyContacts && !part2.notifyContacts)) {
            continue;
        }

        ContactPairTouch touch;
        touch.aIsFirst = ObjectHandleLess(part1.component, part2.component);
        const BodyPart& partA = touch.aIsFirst ? part1 : part2;
        const BodyPart& partB = touch.aIsFirst ? part2 : part1;
        touch.entry.componentA = partA.component;
        touch.entry.componentB = partB.component;
        touch.entry.actorA = partA.actor;
        touch.entry.actorB = partB.actor;
        touch.entry.bodyA = touch.aIsFirst ? handle1 : handle2;
        touch.entry.bodyB = touch.aIsFirst ? handle2 : handle1;
        touch.entry.partA = touch.aIsFirst ? notice.part1 : notice.part2;
        touch.entry.partB = touch.aIsFirst ? notice.part2 : notice.part1;
        touch.entry.notifyA = partA.notifyContacts;
        touch.entry.notifyB = partB.notifyContacts;
        touch.notice = &notice;
        touch.impulse = impulse;
        // 시작은 이 하위 형상 쌍이 실제로 민 접촉(solver·CCD 충격량)이나 probe 접촉만이다 — body
        // 쌍 충격량이 아니다(weld 부분마다, UE 형상 쌍마다 거름). 이어짐은 speculative 접촉도
        // 센다(5.4.1절 — 깜빡임 방지).
        touch.starts = notice.Pushes();
        touch.order = contactTouches_.Size();
        if (!contactTouches_.TryPushBack(touch)) {
            ++lostContactChanges_;
        }
    }
}

void JoltPhysicsScene::UpdateContactPairs(bool noticesLost) noexcept {
    // 쌍 키 순, 같은 키는 통지 순이다.
    algo::Sort(contactTouches_.View(),
               [](const ContactPairTouch& a, const ContactPairTouch& b) noexcept {
                   const int order = ComparePairKey(a.entry, b.entry);
                   return order != 0 ? order < 0 : a.order < b.order;
               });

    // 장부 병합 결과 칸을 미리 잡는다(병합 중 실패로 쌍을 잃으면 끝 없는 시작이 생긴다).
    if (!nextContactPairs_.TryReserve(contactPairs_.Size() + contactTouches_.Size())) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} could not update {Count} contact pairs (out of memory); "
                     "contact begin and end events were skipped this step",
                     steps_, contactPairs_.Size());
        contactTouches_.Clear();
        lostContactChanges_ = 0;
        return;
    }

    // 끝 판정은 이번 step 통지가 온전할 때만 한다(잃은 통지의 쌍을 끝으로 잘못 보지 않게).
    const bool judgeEnds = !noticesLost && lostContactChanges_ == 0;
    nextContactPairs_.Clear();
    contactBegins_.Clear();

    // 같은 키 묶음 [begin, end)에서 아직 받지 않은 쪽마다 시작을 쌓는다: 그 쪽 부분이 알림을
    // 켜고 실제로 민 첫 통지로 hit를 채운다(그런 통지가 없으면 그 쪽은 시작이 없다).
    auto pushBegins = [&](usize begin, usize end, ContactPairEntry& entry) noexcept {
        for (int side = 0; side < 2; ++side) {
            const bool sideA = side == 0;
            if (sideA ? entry.notifyA : entry.notifyB) {
                continue;
            }

            const ContactPairTouch* chosen = nullptr;
            for (usize index = begin; index < end; ++index) {
                const ContactPairTouch& touch = contactTouches_[index];
                if (touch.starts && (sideA ? touch.entry.notifyA : touch.entry.notifyB)) {
                    chosen = &touch;
                    break;
                }
            }

            if (chosen == nullptr) {
                continue;
            }

            const BodySlot* meSlot = FindSlot(sideA ? chosen->entry.bodyA : chosen->entry.bodyB);
            const BodySlot* otherSlot = FindSlot(sideA ? chosen->entry.bodyB : chosen->entry.bodyA);
            if (meSlot == nullptr || otherSlot == nullptr) {
                continue;
            }

            PhysicsContactChange change;
            change.began = true;
            const bool receiverIsFirst = sideA ? chosen->aIsFirst : !chosen->aIsFirst;
            FillContactHit(*meSlot, *otherSlot, receiverIsFirst, *chosen->notice, chosen->impulse,
                           change.contact);
            if (contactBegins_.TryPushBack(change)) {
                (sideA ? entry.notifyA : entry.notifyB) = true;
            } else {
                ++lostContactChanges_;
            }
        }
    };

    usize pair = 0;
    usize touch = 0;
    while (pair < contactPairs_.Size() || touch < contactTouches_.Size()) {
        int order = 0;
        if (pair == contactPairs_.Size()) {
            order = 1;
        } else if (touch == contactTouches_.Size()) {
            order = -1;
        } else {
            order = ComparePairKey(contactPairs_[pair], contactTouches_[touch].entry);
        }

        if (order < 0) {
            // 이번 step 통지가 없는 장부 칸이다.
            const ContactPairEntry& entry = contactPairs_[pair];
            if (judgeEnds && ContactPairEnded(entry)) {
                PushContactEnded(entry, entry.notifyA, entry.notifyB);
            } else {
                // 시작을 받은 쪽의 마지막 접촉 부분이 알림을 껐으면 그 쪽만 끝이다(잠듦·통지
                // 유무와 상관없다 — 5.4.1절 알림 표지 바꾸기).
                ContactPairEntry kept = entry;
                kept.notifyA = entry.notifyA &&
                               !PartTurnedOffNotify(entry.bodyA, entry.partA, entry.componentA);
                kept.notifyB = entry.notifyB &&
                               !PartTurnedOffNotify(entry.bodyB, entry.partB, entry.componentB);
                PushContactEnded(entry, entry.notifyA && !kept.notifyA,
                                 entry.notifyB && !kept.notifyB);
                if (kept.notifyA || kept.notifyB) {
                    (void)nextContactPairs_.TryPushBack(kept);
                }
            }

            ++pair;
            continue;
        }

        // 묶음 안에 그 쪽 부분이 알림을 켠 통지가 있는지다(받는 쪽 알림 표지의 지금 값).
        usize end = touch + 1;
        bool notifyA = contactTouches_[touch].entry.notifyA;
        bool notifyB = contactTouches_[touch].entry.notifyB;
        while (end < contactTouches_.Size() &&
               ComparePairKey(contactTouches_[end].entry, contactTouches_[touch].entry) == 0) {
            notifyA = notifyA || contactTouches_[end].entry.notifyA;
            notifyB = notifyB || contactTouches_[end].entry.notifyB;
            ++end;
        }

        ContactPairEntry entry = contactTouches_[touch].entry;
        entry.notifyA = false;
        entry.notifyB = false;
        if (order == 0) {
            // 이어지는 쌍이다: 마지막 접촉 body·부분만 바꾼다. 시작을 받은 쪽이 알림을 껐으면 그
            // 쪽만 끝이다(5.4.1절 알림 표지 바꾸기).
            const ContactPairEntry& previous = contactPairs_[pair];
            entry.notifyA = previous.notifyA && notifyA;
            entry.notifyB = previous.notifyB && notifyB;
            PushContactEnded(previous, previous.notifyA && !notifyA, previous.notifyB && !notifyB);
            ++pair;
        }

        // 아직 받지 않은 쪽(새 쌍·접촉 중 알림을 켠 쪽)은 실제로 민 통지가 있으면 시작이다.
        pushBegins(touch, end, entry);
        if (entry.notifyA || entry.notifyB) {
            (void)nextContactPairs_.TryPushBack(entry);
        }

        touch = end;
    }

    // 스텝 안은 끝 → 시작 순이다(5.4.1절).
    if (!contactChanges_.TryAppend(contactBegins_.View())) {
        lostContactChanges_ += contactBegins_.Size();
    }

    Array<ContactPairEntry> previous = Move(contactPairs_);
    contactPairs_ = Move(nextContactPairs_);
    nextContactPairs_ = Move(previous);
    nextContactPairs_.Clear();
    contactBegins_.Clear();
    contactTouches_.Clear();
    if (lostContactChanges_ != 0) {
        Log::Warning(LogPhysics,
                     "Physics step {Step} could not store {Count} contact pair changes (out of "
                     "memory); some contact begin or end events were not reported",
                     steps_, lostContactChanges_);
        lostContactChanges_ = 0;
    }
}

bool JoltPhysicsScene::ContactPairEnded(const ContactPairEntry& entry) const noexcept {
    const BodySlot* slotA = FindSlot(entry.bodyA);
    const BodySlot* slotB = FindSlot(entry.bodyB);
    if (slotA == nullptr || slotB == nullptr) {
        return true;
    }

    if (!PartStillTouches(*slotA, entry.partA, entry.componentA) ||
        !PartStillTouches(*slotB, entry.partB, entry.componentB)) {
        return true;
    }

    // 둘 다 잠들었거나 움직이지 않는 body면 Jolt가 접촉을 더 알리지 않을 뿐 닿아 있다(잠듦은 끝이
    // 아니다). 한쪽이라도 깨어 있는데 통지가 없으면 떨어졌다.
    const JPH::BodyInterface& bodies = system_.GetBodyInterfaceNoLock();
    return bodies.IsActive(slotA->body) || bodies.IsActive(slotB->body);
}

bool JoltPhysicsScene::PartStillTouches(const BodySlot& slot, uint32 part,
                                        ObjectHandle component) const noexcept {
    if (slot.physicsDisabled || part >= slot.parts.Size()) {
        return false;
    }

    const BodyPart& value = slot.parts[part];
    return value.component == component && (CollisionEnabledHasPhysics(value.collisionEnabled) ||
                                            CollisionEnabledHasProbe(value.collisionEnabled));
}

bool JoltPhysicsScene::PartTurnedOffNotify(PhysicsBodyHandle body, uint32 part,
                                           ObjectHandle component) const noexcept {
    const BodySlot* slot = FindSlot(body);
    if (slot == nullptr || part >= slot->parts.Size()) {
        return false;
    }

    const BodyPart& value = slot->parts[part];
    return value.component == component && !value.notifyContacts;
}

void JoltPhysicsScene::PushContactEnded(const ContactPairEntry& entry, bool endA,
                                        bool endB) noexcept {
    auto push = [&](bool sideA) noexcept {
        PhysicsContactChange change;
        change.began = false;
        PhysicsContactHit& contact = change.contact;
        contact.myComponent = sideA ? entry.componentA : entry.componentB;
        contact.myActor = sideA ? entry.actorA : entry.actorB;
        contact.otherComponent = sideA ? entry.componentB : entry.componentA;
        contact.otherActor = sideA ? entry.actorB : entry.actorA;
        contact.hit.component = contact.otherComponent;
        contact.hit.actor = contact.otherActor;
        if (!contactChanges_.TryPushBack(change)) {
            ++lostContactChanges_;
        }
    };

    if (endA) {
        push(true);
    }

    if (endB) {
        push(false);
    }
}

Span<const PhysicsContactChange> JoltPhysicsScene::TakeContactChanges() noexcept {
    AssertNotStepping();
    // 두 버퍼를 바꿔 쥐어 쌓는 쪽이 지난 프레임 용량을 다시 쓴다.
    Array<PhysicsContactChange> previous = Move(takenContactChanges_);
    takenContactChanges_ = Move(contactChanges_);
    contactChanges_ = Move(previous);
    contactChanges_.Clear();
    return takenContactChanges_.View();
}

} // namespace rocks::physics
