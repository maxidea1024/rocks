#include "SmartObjectConditions.h"
#include "SmartObjectWorldState.h"

#include <Base/Compiler.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/TagValues.h>

// Smart Object 찾기다(Docs/Design/SmartObject 4.7절).
namespace rocks {

namespace {

// point가 box 안에 있고 경계 위가 아닌지다(UE FBox::IsInside).
bool IsStrictlyInside(const Box<double>& box, const Vec3d& point) noexcept {
    return point.x > box.min.x && point.x < box.max.x && point.y > box.min.y &&
           point.y < box.max.y && point.z > box.min.z && point.z < box.max.z;
}

struct DefinitionHash {
    uint64 operator()(const SmartObjectTemplate* definition) const noexcept {
        return MixHash(reinterpret_cast<uint64>(definition));
    }
};

} // namespace

// 한 번의 찾기다. 후보를 모으고(Add), 등록 순서로 거른다(Run).
class SmartObjectSubsystem::Search {
public:
    Search(SmartObjectSubsystem& owner, const SmartObjectRequestFilter& filter,
           const InstancedStruct<>& user, Array<SmartObjectSlotHandle>& out,
           bool firstOnly) noexcept
        : owner_(owner), filter_(filter), user_(user), out_(out), firstOnly_(firstOnly),
          userTags_(*owner.state_->dictionary, owner.allocator_), candidates_(owner.allocator_),
          matches_(owner.allocator_) {
    }

    // 후보를 더한다. 없는 객체는 건너뛴다.
    Result<void> Add(SmartObjectHandle object) noexcept {
        const SmartObjectRuntime* const found = owner_.FindLive(object);
        return found != nullptr ? candidates_.TryPushBack({found->serial, object})
                                : Result<void>::Success();
    }

    // 후보를 걸러 결과를 out에 넣는다. 실패하면 out을 비운다.
    Result<void> Run() noexcept {
        auto finished = Visit();
        if (!finished) {
            out_.Clear();
        }

        return finished;
    }

private:
    struct Candidate {
        uint64 serial = 0;
        SmartObjectHandle object;
    };

    // 정의 하나를 거른 결과다. 자리마다 요청에 맞는지다.
    struct DefinitionMatch {
        explicit DefinitionMatch(Allocator& allocator) noexcept
            : slots(allocator), user(allocator) {
        }

        Array<bool> slots;
        // 사용자 값의 멤버와 조건 문맥의 짝이다. 조건을 평가하지 않으면 비어 있다.
        Array<SmartObjectUserLink> user;
        bool any = false;
    };

    Result<void> Visit() noexcept {
        if (auto resolved =
                tags::TryToTagIdSet(*owner_.state_->dictionary, filter_.userTags, userTags_);
            !resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        candidates_.Sort([](const Candidate& left, const Candidate& right) noexcept {
            return left.serial < right.serial;
        });
        uint64 previous = 0;
        for (const Candidate& candidate : candidates_) {
            // 같은 Actor를 두 번 받았으면 같은 객체가 이어서 온다.
            if (candidate.serial == previous) {
                continue;
            }

            previous = candidate.serial;
            if (auto visited = VisitObject(candidate.object); !visited) {
                return visited;
            }

            if (firstOnly_ && !out_.IsEmpty()) {
                break;
            }
        }

        return Result<void>::Success();
    }

    Result<void> VisitObject(SmartObjectHandle object) noexcept {
        SmartObjectRuntime& found = *owner_.FindLive(object);
        // UE와 같이 꺼진 객체는 includeDisabledSlots여도 거른다.
        if (!found.IsEnabled()) {
            return Reject(SlotOf(object, 0), SmartObjectRejection::Reason::ObjectDisabled);
        }

        if (filter_.predicate != nullptr) {
            ReadScope reading(owner_);
            if (!filter_.predicate(filter_.predicateData, object)) {
                return Reject(SlotOf(object, 0), SmartObjectRejection::Reason::Predicate);
            }
        }

        const auto matched = MatchDefinition(*found.definition);
        if (!matched) {
            return Result<void>::Failure(matched.Error());
        }

        const DefinitionMatch& match = *matched.Value();
        if (!match.any) {
            return Reject(SlotOf(object, 0), SmartObjectRejection::Reason::Definition);
        }

        // 조건이 저장소를 옮기거나 객체를 없애지 못한다.
        ReadScope reading(owner_);
        if (!filter_.evaluateConditions || !found.definition->ConditionLayout()) {
            return VisitSlots(found, object, match, nullptr);
        }

        SmartObjectConditionContext conditions(owner_, *owner_.world_, found, object);
        conditions.SetUser(user_, match.user.View());
        return conditions.IsTrue(found.conditions)
                   ? VisitSlots(found, object, match, &conditions)
                   : Reject(SlotOf(object, 0), SmartObjectRejection::Reason::ObjectConditions);
    }

    // conditions가 없으면 자리의 조건을 보지 않는다.
    Result<void> VisitSlots(SmartObjectRuntime& found, SmartObjectHandle object,
                            const DefinitionMatch& match,
                            SmartObjectConditionContext* conditions) noexcept {
        for (usize index = 0; index < found.slots.Size(); ++index) {
            if (auto visited =
                    VisitSlot(found.slots[index], SlotOf(object, index), match, conditions);
                !visited) {
                return visited;
            }

            if (firstOnly_ && !out_.IsEmpty()) {
                break;
            }
        }

        return Result<void>::Success();
    }

    Result<void> VisitSlot(SmartObjectSlotRuntime& slot, SmartObjectSlotHandle handle,
                           const DefinitionMatch& match,
                           SmartObjectConditionContext* conditions) noexcept {
        if (!match.slots[handle.slot]) {
            return Reject(handle, SmartObjectRejection::Reason::SlotDefinition);
        }

        if (!slot.enabled && !filter_.includeDisabledSlots) {
            return Reject(handle, SmartObjectRejection::Reason::SlotDisabled);
        }

        if (!filter_.includeClaimedSlots && !slot.CanTake(filter_.claimPriority)) {
            return Reject(handle, SmartObjectRejection::Reason::SlotClaimed);
        }

        if (conditions != nullptr) {
            conditions->SetSlot(handle);
            if (!conditions->IsTrue(slot.conditions)) {
                return Reject(handle, SmartObjectRejection::Reason::SlotConditions);
            }
        }

        return out_.TryPushBack(handle);
    }

    // 정의에 적힌 것만으로 거른다. 정의마다 한 번 계산한다. 결과는 다음 호출까지 유효하다.
    Result<const DefinitionMatch*> MatchDefinition(const SmartObjectTemplate& definition) noexcept {
        using Output = Result<const DefinitionMatch*>;
        if (const DefinitionMatch* const known = matches_.Find(&definition)) {
            return Output::Success(known);
        }

        DefinitionMatch match(owner_.allocator_);
        const usize count = definition.Slots().Size();
        if (auto reserved = match.slots.TryReserve(count); !reserved) {
            return Output::Failure(reserved.Error());
        }

        for (usize index = 0; index < count; ++index) {
            const bool matches = MatchesSlot(definition, index);
            match.any = match.any || matches;
            (void)match.slots.TryPushBack(matches);
        }

        if (match.any && filter_.evaluateConditions && definition.ConditionLayout()) {
            if (auto linked = LinkSmartObjectUser(user_, *definition.ConditionLayout(), match.user);
                !linked) {
                return Output::Failure(linked.Error());
            }
        }

        auto added = matches_.FindOrAdd(&definition, Move(match));
        return added ? Output::Success(added.Value().value) : Output::Failure(added.Error());
    }

    bool MatchesSlot(const SmartObjectTemplate& definition, usize slot) const noexcept {
        if (!definition.MatchesUser(slot, userTags_)) {
            return false;
        }

        if (!filter_.activityRequirements.IsEmpty() &&
            !tags::MatchesQuery(filter_.activityRequirements,
                                definition.Slots()[slot].activityTags)) {
            return false;
        }

        if (filter_.behaviorClasses.IsEmpty()) {
            return true;
        }

        for (const ClassRef<SmartObjectBehaviorDefinition>& type : filter_.behaviorClasses) {
            if (!type.IsNull() && definition.FindBehavior(slot, type.Id()) != nullptr) {
                return true;
            }
        }

        return false;
    }

    Result<void> Reject(SmartObjectSlotHandle slot, SmartObjectRejection::Reason reason) noexcept {
#if ROCKS_BUILD_RELEASE
        static_cast<void>(slot);
        static_cast<void>(reason);
        return Result<void>::Success();
#else
        return filter_.rejections != nullptr
                   ? filter_.rejections->TryPushBack(SmartObjectRejection{slot, reason})
                   : Result<void>::Success();
#endif
    }

    SmartObjectSubsystem& owner_;
    const SmartObjectRequestFilter& filter_;
    const InstancedStruct<>& user_;
    Array<SmartObjectSlotHandle>& out_;
    bool firstOnly_ = false;
    tags::TagIdSet userTags_;
    Array<Candidate> candidates_;
    HashMap<const SmartObjectTemplate*, DefinitionMatch, DefinitionHash> matches_;
};

Result<void> SmartObjectSubsystem::FindInBox(const Box<double>& box,
                                             const SmartObjectRequestFilter& filter,
                                             const InstancedStruct<>& user, bool firstOnly,
                                             Array<SmartObjectSlotHandle>& out) noexcept {
    out.Clear();
    if (!box.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!state_ || state_->phase != SmartObjectPhase::Running) {
        return Result<void>::Success();
    }

    FlushMoves();
    Array<uint32> indices(allocator_);
    if (auto found = state_->index.Find(box, indices); !found) {
        return found;
    }

    Search search(*this, filter, user, out, firstOnly);
    for (const uint32 index : indices) {
        if (!IsStrictlyInside(box, state_->objects.ElementAt(index).transform.translation)) {
            continue;
        }

        if (auto added = search.Add(ToSmartObjectHandle(state_->objects.HandleAt(index))); !added) {
            return added;
        }
    }

    return search.Run();
}

Result<void> SmartObjectSubsystem::FindSmartObjects(const Box<double>& box,
                                                    const SmartObjectRequestFilter& filter,
                                                    const InstancedStruct<>& user,
                                                    Array<SmartObjectSlotHandle>& out) noexcept {
    return FindInBox(box, filter, user, false, out);
}

Result<SmartObjectSlotHandle>
SmartObjectSubsystem::FindSmartObject(const Box<double>& box,
                                      const SmartObjectRequestFilter& filter,
                                      const InstancedStruct<>& user) noexcept {
    Array<SmartObjectSlotHandle> found(allocator_);
    if (auto searched = FindInBox(box, filter, user, true, found); !searched) {
        return Result<SmartObjectSlotHandle>::Failure(searched.Error());
    }

    return Result<SmartObjectSlotHandle>::Success(found.IsEmpty() ? SmartObjectSlotHandle{}
                                                                  : found[0]);
}

Result<void> SmartObjectSubsystem::FindSmartObjectsInActors(
    Span<const ObjectHandle> actors, const SmartObjectRequestFilter& filter,
    const InstancedStruct<>& user, Array<SmartObjectSlotHandle>& out) noexcept {
    out.Clear();
    if (!state_ || state_->phase != SmartObjectPhase::Running) {
        return Result<void>::Success();
    }

    Array<SmartObjectHandle> objects(allocator_);
    for (const ObjectHandle actor : actors) {
        if (!world_->HasActor(actor)) {
            continue;
        }

        if (auto added = AppendActorObjects(actor, objects); !added) {
            return added;
        }
    }

    Search search(*this, filter, user, out, false);
    for (const SmartObjectHandle object : objects) {
        if (auto added = search.Add(object); !added) {
            return added;
        }
    }

    return search.Run();
}

Result<void> SmartObjectSubsystem::FindSlots(SmartObjectHandle object,
                                             const SmartObjectRequestFilter& filter,
                                             const InstancedStruct<>& user,
                                             Array<SmartObjectSlotHandle>& out) noexcept {
    out.Clear();
    if (FindLive(object) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Search search(*this, filter, user, out, false);
    if (auto added = search.Add(object); !added) {
        return added;
    }

    return search.Run();
}

} // namespace rocks
