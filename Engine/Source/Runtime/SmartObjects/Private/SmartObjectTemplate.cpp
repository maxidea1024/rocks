#include <Platform/Fatal.h>
#include <SmartObjects/SmartObjectTemplate.h>

// 정의의 실행 사본을 읽는 함수들이다(Docs/Design/SmartObject 3.3–3.5절).
namespace rocks {

namespace {

const SmartObjectRuntimeBehavior*
FirstBehaviorOf(const Array<SmartObjectTemplate::Behavior>& behaviors, TypeId type) noexcept {
    for (const SmartObjectTemplate::Behavior& entry : behaviors) {
        if (entry.type.IsA(type)) {
            return entry.behavior.Get();
        }
    }

    return nullptr;
}

// 빈 질의는 누구나 맞는다. MatchesQuery는 빈 질의에 거짓이다.
bool MatchesUserQuery(const tags::TagQuery& query, const tags::TagIdSet& userTags) noexcept {
    return query.IsEmpty() || tags::MatchesQuery(query, userTags);
}

} // namespace

usize SmartObjectTemplate::FindSlot(const Guid& id) const noexcept {
    for (usize index = 0; index < slots_.Size(); ++index) {
        if (slots_[index].id == id) {
            return index;
        }
    }

    return IndexNone;
}

Transform SmartObjectTemplate::SlotTransform(usize slot, const Transform& object) const noexcept {
    if (slot >= slots_.Size()) {
        platform::Fatal("SmartObjectTemplate slot index out of range");
    }

    return Transform3d::MultiplyDiscardShear(slots_[slot].local.ToTransform3d(),
                                             object.ToTransform3d())
        .ToTransform();
}

const SmartObjectRuntimeBehavior* SmartObjectTemplate::FindBehavior(usize slot,
                                                                    TypeId type) const noexcept {
    if (slot >= slots_.Size()) {
        platform::Fatal("SmartObjectTemplate slot index out of range");
    }

    const SmartObjectRuntimeBehavior* const own = FirstBehaviorOf(slots_[slot].behaviors, type);
    return own != nullptr ? own : FirstBehaviorOf(defaultBehaviors_, type);
}

bool SmartObjectTemplate::MatchesUser(usize slot, const tags::TagIdSet& userTags) const noexcept {
    if (slot >= slots_.Size()) {
        platform::Fatal("SmartObjectTemplate slot index out of range");
    }

    const tags::TagQuery& slotQuery = slots_[slot].userTagFilter;
    switch (userTagsFilteringPolicy_) {
    case SmartObjectTagFilteringPolicy::NoFilter:
        return true;
    case SmartObjectTagFilteringPolicy::Combine:
        return MatchesUserQuery(userTagFilter_, userTags) && MatchesUserQuery(slotQuery, userTags);
    case SmartObjectTagFilteringPolicy::Override:
        return MatchesUserQuery(slotQuery.IsEmpty() ? userTagFilter_ : slotQuery, userTags);
    }

    return false;
}

const char* DescribeSmartObjectIssue(SmartObjectDefinitionIssue::Kind kind) noexcept {
    using Kind = SmartObjectDefinitionIssue::Kind;
    switch (kind) {
    case Kind::NoSlots:
        return "the definition has no slots";
    case Kind::TooManySlots:
        return "the definition has more than 65535 slots";
    case Kind::EmptySlot:
        return "the slot entry is empty";
    case Kind::UnreadableSlot:
        return "the slot object can't be read";
    case Kind::RepeatedSlot:
        return "the slot object is listed twice";
    case Kind::InvalidSlotId:
        return "the slot id is empty or used twice";
    case Kind::InvalidSlotTransform:
        return "the slot offset or rotation is not finite";
    case Kind::EmptyBehavior:
        return "a behavior entry is empty";
    case Kind::MissingBehavior:
        return "the slot has no behavior and the definition has no default one";
    case Kind::MalformedUserTagFilter:
        return "the user tag filter is malformed";
    case Kind::MissingConditionSchema:
        return "there are conditions but the definition has no condition schema";
    case Kind::InvalidEntrance:
        return "an entrance has a value that is not finite or a transition check radius of zero";
    case Kind::InvalidUserCollision:
        return "a user collision has an unusable capsule size";
    case Kind::UnknownLinkedSlot:
        return "a slot link points to a slot that is not in the definition";
    case Kind::UnsupportedParameter:
        return "a parameter type can hold a reference to a world object";
    case Kind::UnknownParameter:
        return "a parameter binding has a source that is not a parameter of the definition";
    case Kind::InvalidBindingTarget:
        return "a parameter binding has a target that is not an object of the definition";
    case Kind::InvalidBindingPath:
        return "a parameter binding has a path that does not lead to a value that can be set";
    case Kind::ReservedBindingTarget:
        return "a parameter binding targets a value that parameters can't change";
    case Kind::IncompatibleBinding:
        return "a parameter binding has a source and a target with incompatible types";
    case Kind::RejectedBindingValue:
        return "a parameter has a value that the target of a binding does not accept";
    case Kind::RepeatedBinding:
        return "a parameter binding has the same target as another one";
    }

    return "unknown problem";
}

} // namespace rocks
