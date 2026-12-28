#include "NetClientReferences.h"
#include "NetCompareReferences.h"
#include "NetFieldChange.h"
#include "NetOriginWire.h"
#include "NetRpcInbox.h"
#include "NetStateTextParts.h"
#include "NetSumReferences.h"

#include <NetReplication/NetClientReplication.h>
#include <Object/ObjectRegistry.h>

// NetClientReplication을 글로 쓴다(Docs/Design/GameNetworking 6.42·6.44절). 읽기만 하고 host를
// 부르지 않는다. 기다리는 까닭은 마지막 적용이 적어 둔 것이다.
namespace rocks::net {

NetObjectId NetClientReplication::IdAt(uint32 index) const noexcept {
    const Slot* slot = index != 0 ? SlotAt(index) : nullptr;
    return slot != nullptr && !slot->parts.IsEmpty() ? NetObjectId(index, slot->generation)
                                                     : NetObjectId{};
}

usize NetClientReplication::CountWaitingFor(const Guid& prefab) const noexcept {
    usize count = 0;
    for (const uint32 index : queue_) {
        const Slot* slot = FindSlot(index);
        count += slot != nullptr && slot->waitingAsset && slot->origin &&
                         slot->origin->Get().prefab == prefab
                     ? 1
                     : 0;
    }

    return count;
}

void NetClientReplication::DescribeWait(const Slot& slot, uint64 nowNs,
                                        StringBuilderBase& out) const noexcept {
    if (!slot.queued) {
        return;
    }

    const double seconds =
        slot.waitReason != WaitReason::None && nowNs > slot.waitingSinceNs
            ? static_cast<double>(nowNs - slot.waitingSinceNs) / NanosecondsPerSecond
            : 0.0;
    switch (slot.waitReason) {
    case WaitReason::None:
        out.Append("  waits for the next apply step\n");
        return;
    case WaitReason::Create:
        out.AppendFormat("  could not be created for {:.1f} s\n", seconds);
        return;
    case WaitReason::Asset:
        out.AppendFormat("  waits for its prefab to load for {:.1f} s\n", seconds);
        return;
    case WaitReason::Entity:
        out.AppendFormat("  waits for {:.1f} s for an earlier object with its entity ID to be "
                         "destroyed\n",
                         seconds);
        return;
    case WaitReason::Write:
        out.AppendFormat("  some values could not be written for {:.1f} s\n", seconds);
        return;
    case WaitReason::Place:
        out.AppendFormat("  could not be moved to its received place for {:.1f} s\n", seconds);
        return;
    case WaitReason::Parent:
    case WaitReason::Cycle:
        break;
    }

    const bool rootWaits = HasPlacement(slot) && (!slot.finished || slot.placePending);
    const NetPlacementAnswer& answer = rootWaits ? slot.answer : PartsAnswer(slot);
    out.AppendFormat("  waits for the object {} is attached to for {:.1f} s: ",
                     StringView(rootWaits ? "it" : "a part"), seconds);
    AppendObjectId(out, answer.blocker);
    if (answer.blockerPart == NetPlacementAnswer::UnknownPart) {
        out.Append(", a part that has not arrived");
    } else if (answer.blockerPart != 0) {
        out.AppendFormat(" part {}", answer.blockerPart);
    }

    switch (answer.state) {
    case NetPlacementState::Ready:
        break;
    case NetPlacementState::Behind:
        out.Append(" (not at its own place yet)");
        break;
    case NetPlacementState::Cycle:
        out.Append(" (attached below this object here)");
        break;
    case NetPlacementState::Missing:
        out.Append(FindSlot(answer.blocker.Index()) != nullptr ? " (not ready here)"
                                                               : " (not here)");
        break;
    }

    out.Append("\n");
}

void NetClientReplication::DescribePart(const Slot& slot, usize number,
                                        StringBuilderBase& out) const noexcept {
    const Part& part = slot.parts[number];
    out.AppendFormat("  part {} ", number);
    if (!part.ref.IsValid()) {
        out.Append("removed\n");
        return;
    }

    const NetSchema& schema = store_.Type(part.ref)->Schema();
    const Span<const NetSchemaField> fields = schema.Fields();
    AppendPartName(out, registry_->Types(), schema.Name(), part.serial, part.type);
    out.AppendFormat(": {} fields, received at {}", fields.Size(), store_.Revision(part.ref));
    {
        NetTextNotes notes(out);
        notes.AddIf(!part.received, "its first state has not arrived");
        notes.AddIf(part.discarded, "discarded: it could not be created or started here");
        notes.AddIf(part.received && !part.made && !part.discarded, "not created yet");
        notes.AddIf(part.made && !part.finished && !part.discarded, "not started yet");
        notes.AddIf(part.placePending, "waits to be placed");
    }

    out.Append("\n");
    NetFieldMask lost;
    NetFieldMask lostPlaced;
    uses_.VisitTargets(part.ref, [&](uint32 field, const NetReferenceTarget& target) noexcept {
        if (target.missing) {
            (target.placed ? lostPlaced : lost).Set(field);
        }
    });
    const NetAudience audience = slot.controlling ? NetAudience::Controller : NetAudience::Observer;
    for (usize field = 0; field < fields.Size(); ++field) {
        out.AppendFormat("    {} {} = ", field, fields[field].name);
        const uint32 revision = store_.FieldRevisions(part.ref)[field];
        if (revision == 0) {
            // 이 연결에 보이지 않는 필드거나 처음 상태가 아직 오지 않았다.
            out.Append("(never received)\n");
            continue;
        }

        if (auto written = schema.DescribeValue(field, store_.State(part.ref), audience,
                                                sumReferences_.Get(), {}, out);
            !written) {
            return; // out이 실패를 기억한다
        }

        out.AppendFormat(" @{}", revision);
        {
            NetTextNotes notes(out);
            notes.AddIf(store_.DirtyFields(part.ref).Test(field), "not written yet");
            notes.AddIf(lost.Test(field), "refers to an object that is not here");
            notes.AddIf(lostPlaced.Test(field), "refers to a level object that is not here");
        }

        out.Append("\n");
    }
}

Result<void> NetClientReplication::DescribeObject(NetObjectId id,
                                                  const NetObjectTextOptions& options,
                                                  StringBuilderBase& out) const noexcept {
    if (id.IsNull() || !(IdAt(id.Index()) == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Slot& slot = *SlotAt(id.Index());
    AppendObjectId(out, id);
    if (!slot.kept) {
        const Part& root = slot.parts[0];
        out.Append(" ");
        AppendPartName(out, registry_->Types(), store_.Type(root.ref)->Schema().Name(), 0,
                       root.type);
    }

    if (!options.label.IsEmpty()) {
        AppendQuoted(out.Append(" "), options.label);
    }

    out.AppendFormat(" client, pass {}\n", lastRevision_);
    if (slot.kept) {
        out.Append("  the server stopped replicating it and left it here\n");
        if (rpcs_) {
            rpcs_->DescribeStream(id, options.nowNs, out);
        }

        return out.Status();
    }

    if (slot.stale) {
        return out.TryAppend("  placed in a level, but it does not exist here; what the server "
                             "sends for it is dropped\n");
    }

    if (slot.level != 0) {
        AppendQuoted(out.Append("  placed in level "), levels_.NameOf(slot.level));
        out.Append(IsAsPlaced(slot) ? "; no value has been received, so it is as it was placed\n"
                                    : "\n");
    }

    out.AppendFormat("  role {}, owned {}, created {}, started {}\n",
                     slot.controlling ? "Controlling" : "Observing", YesNo(slot.owned),
                     YesNo(slot.spawned), YesNo(slot.finished));
    AppendOrigin(out, OriginOf(slot.origin));
    if (slot.discarded) {
        out.AppendFormat("  discarded: it could not be created or started here ({}); later values "
                         "are only kept in the state\n",
                         ErrorCodeName(slot.discardError));
    }

    if (slot.detaching) {
        out.Append("  the server stopped replicating it; it is released once its last values are "
                   "written\n");
    }

    if (slot.doomed) {
        out.Append("  the server destroyed it; it is removed once the RPCs received for it have "
                   "run\n");
    }

    if (slot.mismatched) {
        out.Append("  its state differed from the server; it waits for the whole state\n");
    } else if (slot.beyondRepair) {
        out.Append("  its state differs from the server even after the whole state arrived\n");
    }

    if (slot.storedOwned != slot.owned || slot.storedControlling != slot.controlling ||
        slot.toldOwned != slot.owned || slot.toldControlling != slot.controlling) {
        out.Append("  the game has not been told about its role yet\n");
    }

    if (slot.changes && !slot.changes->entries.IsEmpty()) {
        out.AppendFormat("  {} changed fields have not been told to the game yet\n",
                         slot.changes->entries.Size());
    }

    DescribeWait(slot, options.nowNs, out);
    if (rpcs_) {
        rpcs_->DescribeStream(id, options.nowNs, out);
    }

    for (usize number = 0; number < slot.parts.Size() && !out.HasFailed(); ++number) {
        DescribePart(slot, number, out);
    }

    return out.Status();
}

bool NetClientReplication::IsAsPlaced(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && IsAsPlaced(*slot);
}

bool NetClientReplication::IsAsPlaced(const Slot& slot) const noexcept {
    for (const Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            for (const uint32 revision : store_.FieldRevisions(part.ref)) {
                if (revision != 0) {
                    return false;
                }
            }
        }
    }

    return slot.level != 0;
}

Result<void> NetClientReplication::DescribeWaitingRpcs(const Guid& rpc,
                                                       StringBuilderBase& out) const noexcept {
    if (rpcs_) {
        rpcs_->DescribeWaiting(rpc, out);
    }

    return out.Status();
}

Result<void> NetClientReplication::DescribeState(StringBuilderBase& out) const noexcept {
    out.AppendFormat("client\nrevision {}, server tick {}, {} objects\nending:", lastRevision_,
                     lastServerTick_, liveCount_ - doomedCount_);
    const auto slotCount = static_cast<uint32>(pages_.Size() * PageSlots);
    bool any = false;
    for (uint32 index = 1; index < slotCount; ++index) {
        if (const Slot* slot = FindSlot(index); slot != nullptr && slot->detaching) {
            AppendObjectId(out.Append(" "), NetObjectId(index, slot->generation));
            any = true;
        }
    }

    out.Append(any ? "\n" : " none\n");
    for (uint32 index = 1; index < slotCount && !out.HasFailed(); ++index) {
        const Slot* slot = FindSlot(index);
        if (slot == nullptr || slot->detaching || slot->doomed) {
            continue;
        }

        AppendStateObject(out, NetObjectId(index, slot->generation),
                          store_.Type(slot->parts[0].ref)->Schema().Name(), slot->owned,
                          slot->controlling);
        if (IsAsPlaced(*slot)) {
            out.Append(StateAsPlaced);
            continue;
        }

        for (usize number = 0; number < slot->parts.Size(); ++number) {
            const Part& part = slot->parts[number];
            if (!part.ref.IsValid()) {
                continue;
            }

            // 받은 적이 있고 지금의 소유로도 보이는 필드다.
            const NetSchema& schema = store_.Type(part.ref)->Schema();
            const NetFieldMask& always = slot->owned ? schema.OwnerFields() : schema.OtherFields();
            NetFieldMask fields;
            for (usize field = 0; field < schema.Fields().Size(); ++field) {
                if (store_.FieldRevisions(part.ref)[field] != 0 &&
                    (always.Test(field) || schema.InitialFields().Test(field))) {
                    fields.Set(field);
                }
            }

            AppendStatePart(out,
                            NetStatePart{.number = number,
                                         .serial = part.serial,
                                         .type = part.type,
                                         .schema = &schema,
                                         .state = store_.State(part.ref),
                                         .fields = fields,
                                         .initial = schema.InitialFields(),
                                         .audience = slot->controlling ? NetAudience::Controller
                                                                       : NetAudience::Observer,
                                         .references = sumReferences_.Get()});
        }
    }

    return out.Status();
}

} // namespace rocks::net
