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
        steps.ForEachOf(actor, [&](ObjectHandle object, TypeId type) noexcept {
            Member* member = Find(object);
            if (member == nullptr &&
                members_.TryPushBack(Member{.object = object, .actor = actor, .inputType = type})) {
                member = &members_.Last();
            }

            if (member == nullptr) {
                return;
            }

            member->isKept = true;
            if (member->inputType != type) {
                // 입력 타입을 바꿔 다시 등록했다. 옛 자리로 오는 것은 모양이 다르다.
                if (member->hasSlot) {
                    (void)inputs.Remove(member->slot);
                }

                member->inputType = type;
                member->hasSlot = false;
                member->isTold = false;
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
            TryGiveSlot(member, schemas, inputs);
        }
    }
}

void NetServerControl::TryGiveSlot(Member& member, const NetSchemaTable& schemas,
                                   NetInputQueue& inputs) noexcept {
    auto slot = Result<uint8>::Failure(ErrorCode::NotFound);
    const uint32 input = NetControlInput(schemas, member.inputType);
    if (input != NetSchemaTable::NotFound) {
        slot = inputs.TryAdd(input != 0 ? schemas.Inputs()[input - 1] : nullptr);
    }

    if (slot) {
        member.input = static_cast<uint16>(input);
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
    // 입력을 모두 채운 뒤에 돈다. 앞 구성원의 스텝이 뒤 구성원의 입력에 섞이지 않는다. Sync 뒤에
    // 게임 코드가 다른 입력 타입으로 다시 등록했으면 input이 null이고 중립으로 돈다.
    for (Member& member : members_) {
        void* const input = steps.ResetInput(member.object, member.inputType);
        const usize at = member.hasSlot ? inputs.Find(member.slot) : inputs.Count();
        member.isReal = at != inputs.Count() && inputs.At(at).source == NetInputSource::Received;
        if (at == inputs.Count() || !inputs.At(at).schema) {
            continue;
        }

        if (input == nullptr ||
            !inputs.At(at).schema->Store(inputs.StateOf(at), input, {.references = &references})) {
            // 일부만 채워졌을 수 있다.
            (void)steps.ResetInput(member.object, member.inputType);
            member.isReal = false;
        }
    }

    const NetStepFlags flags = NetStepFlags::Authority | NetStepFlags::FirstRun;
    for (const Member& member : members_) {
        const auto number = references.FindObject(member.object, false);
        step.flags = member.isReal ? flags | NetStepFlags::InputReal : flags;
        // 번호가 없으면 서버만 돌린다.
        step.randomSeed = number && number.Value().IsNumbered() ? NetControlSeed(number.Value())
                                                                : MixHash(member.object.slot + 1);
        (void)steps.Step(member.object, step);
    }
}

bool NetServerControl::MovesRootOf(const NetStepSubsystem& steps, ObjectHandle actor,
                                   NetReferenceCodec& references) const noexcept {
    for (const Member& member : members_) {
        if (member.hasSlot && member.actor == actor &&
            steps.FindMovedRoot(member.object) == actor) {
            const auto number = references.FindObject(member.object, false);
            if (number && number.Value().IsNumbered()) {
                return true;
            }
        }
    }

    return false;
}

void NetServerControl::EndStep(NetStepSubsystem& steps, const NetServerReplication& replication,
                               const NetSchemaTable& schemas, ObjectRegistry& registry,
                               const ObjectAccessContext& access) noexcept {
    for (Member& member : members_) {
        member.isSettled = false;
        const NetObjectPart* part = replication.PartOf(replication.FindReference(member.object));
        if (part == nullptr) {
            continue;
        }

        auto borrowed = registry.ResolveForWrite<Object>(access, member.object);
        auto object =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (!object) {
            continue;
        }

        const NetTypeSchema& type = *schemas.At(part->schema);
        member.isSettled = !type.SettlePredicted(*object.Value(), {}).IsEmpty();
        // CaptureState는 필드에 그냥 쓴다. 정말 바뀌었는지는 송신 때의 양자화가 가린다.
        for (usize field = 0; field < type.Schema().Fields().Size(); ++field) {
            if (type.Schema().PredictedFields().Test(field)) {
                const uint32 number = type.Schema().Fields()[field].source;
                (void)registry.MarkNetDirty(
                    access, member.object,
                    type.Type().FieldOps(type.Type().NetFieldAt(number))->fieldId);
            }
        }
    }

    // 여기서부터 게임 코드가 돈다.
    for (usize index = 0; index < members_.Size(); ++index) {
        if (members_[index].isSettled) {
            (void)steps.Restore(members_[index].object);
        }
    }
}

Span<const NetControlMember>
NetServerControl::Describe(NetReferenceCodec& references,
                           NetControlMember (&members)[NetMaxInputMembers]) noexcept {
    const auto find = [&](ObjectHandle object) noexcept {
        const auto number = references.FindObject(object, false);
        return number && number.Value().IsNumbered() ? number.Value() : NetObjectReference{};
    };
    usize count = 0;
    for (Member& member : members_) {
        if (!member.hasSlot) {
            continue;
        }

        const NetObjectReference number = find(member.object);
        if (!number.IsNull()) {
            members[count++] = {.slot = member.slot, .input = member.input, .object = number};
        } else if (!member.isTold && !find(member.actor).IsNull()) {
            member.isTold = true;
            Log::Error(LogNetGame,
                       "Component {Object} runs its steps without the input of its player: it is "
                       "not replicated, so the client cannot find it. Give it a replicated field "
                       "or call SetReplicated",
                       member.object.slot);
        }
    }

    return Span<const NetControlMember>(members, count);
}

} // namespace rocks::net
