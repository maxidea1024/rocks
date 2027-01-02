#include "NetServerControl.h"

#include "NetControlStep.h"
#include "NetGameLog.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::net {

NetServerControl::Member* NetServerControl::Find(ObjectHandle object) noexcept {
    for (Member& member : members_) {
        if (member.object == object) {
            return &member;
        }
    }

    return nullptr;
}

void NetServerControl::Sync(const NetStepSubsystem& steps, Span<const ObjectHandle> actors,
                            const NetSchemaTable& schemas, NetInputQueue& inputs) noexcept {
    for (Member& member : members_) {
        member.isKept = false;
    }

    for (const ObjectHandle actor : actors) {
        steps.ForEachOf(actor, [&](ObjectHandle object, TypeId) noexcept {
            Member* member = Find(object);
            if (member == nullptr && members_.TryPushBack(Member{.object = object})) {
                member = &members_.Last();
            }

            if (member != nullptr) {
                member->isKept = true;
            }
        });
    }

    // 빠진 것의 자리를 먼저 비운다. 새 것이 그만큼 더 들어간다.
    usize kept = 0;
    for (const Member& member : members_) {
        if (member.isKept) {
            members_[kept++] = member;
        } else if (member.hasSlot) {
            (void)inputs.Remove(member.slot);
        }
    }

    (void)members_.TryRemoveAt(kept, members_.Size() - kept);
    for (Member& member : members_) {
        if (!member.hasSlot) {
            TryGiveSlot(member, *steps.FindInputType(member.object), schemas, inputs);
        }
    }
}

void NetServerControl::TryGiveSlot(Member& member, TypeId inputType, const NetSchemaTable& schemas,
                                   NetInputQueue& inputs) noexcept {
    SharedPtr<const NetInputSchema> schema;
    auto slot = Result<uint8>::Failure(ErrorCode::NotFound);
    if (inputType != TypeId{}) {
        schema = schemas.FindInput(inputType);
    }

    if (schema || inputType == TypeId{}) {
        slot = inputs.TryAdd(Move(schema));
    }

    if (slot) {
        member.slot = slot.Value();
        member.hasSlot = true;
    } else if (!member.isTold && slot.Error() != ErrorCode::OutOfMemory) {
        member.isTold = true;
        Log::Error(LogNetGame,
                   "Object {Object} runs its steps without the input of its player: {Error}. A "
                   "player controls at most {Most} steppable objects, whose inputs must fit in "
                   "{Bits} bits and have types registered before the world opened",
                   member.object.slot, ErrorCodeName(slot.Error()), NetMaxInputMembers,
                   NetMaxInputTickBits);
    }
}

void NetServerControl::Run(NetStepSubsystem& steps, const NetInputGroup& inputs,
                           NetStepContext step, NetReferenceCodec& references) noexcept {
    // 입력을 모두 채운 뒤에 돈다. 앞 구성원의 스텝이 뒤 구성원의 입력에 섞이지 않는다.
    for (Member& member : members_) {
        void* const input = steps.ResetInput(member.object);
        const usize at = member.hasSlot ? inputs.Find(member.slot) : inputs.Count();
        member.isReal = at != inputs.Count() && inputs.At(at).source == NetInputSource::Received;
        if (input == nullptr || at == inputs.Count() || !inputs.At(at).schema) {
            continue;
        }

        if (!inputs.At(at).schema->Store(inputs.StateOf(at), input, {.references = &references})) {
            // 일부만 채워졌을 수 있다.
            (void)steps.ResetInput(member.object);
            member.isReal = false;
        }
    }

    const NetStepFlags flags = NetStepFlags::Authority | NetStepFlags::FirstRun;
    for (const Member& member : members_) {
        const auto number = references.FindObject(member.object, false);
        step.flags = member.isReal ? flags | NetStepFlags::InputReal : flags;
        step.randomSeed = NetControlSeed(number ? number.Value() : NetObjectReference{});
        (void)steps.Step(member.object, step);
    }
}

Span<const NetControlMember>
NetServerControl::Describe(NetReferenceCodec& references,
                           NetControlMember (&members)[NetMaxInputMembers]) const noexcept {
    usize count = 0;
    for (const Member& member : members_) {
        const auto number = references.FindObject(member.object, false);
        if (member.hasSlot && number && number.Value().IsNumbered()) {
            members[count++] = {.slot = member.slot, .object = number.Value()};
        }
    }

    return Span<const NetControlMember>(members, count);
}

} // namespace rocks::net
