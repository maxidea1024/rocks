#include "NetOriginWire.h"
#include "NetServerReferences.h"
#include "NetStateTextParts.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"
#include "NetTrafficMeter.h"

#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRegistry.h>

// NetServerReplication을 글로 쓴다(Docs/Design/GameNetworking 6.42–6.44절). 읽기만 한다.
namespace rocks::net {
namespace {

const char* StateName(NetRecordState state) noexcept {
    switch (state) {
    case NetRecordState::None:
        return "None";
    case NetRecordState::Creating:
        return "Creating";
    case NetRecordState::Present:
        return "Present";
    case NetRecordState::Destroying:
        return "Destroying";
    case NetRecordState::Paused:
        return "Paused";
    case NetRecordState::Binding:
        return "Binding";
    }

    return "None";
}

const char* EndName(uint8 end) noexcept {
    switch (static_cast<NetRecordEnd>(end)) {
    case NetRecordEnd::Destroyed:
        return "destroyed";
    case NetRecordEnd::OutOfScope:
        return "out of scope";
    case NetRecordEnd::Detached:
        return "detached";
    }

    return "destroyed";
}

const char* RequiredName(NetRequired required) noexcept {
    return required == NetRequired::None ? "no" : required == NetRequired::Owner ? "owner" : "all";
}

const char* FilterName(NetObjectFilter filter) noexcept {
    switch (filter) {
    case NetObjectFilter::Always:
        return "Always";
    case NetObjectFilter::OwnerOnly:
        return "OwnerOnly";
    case NetObjectFilter::Spatial:
        return "Spatial";
    case NetObjectFilter::Custom:
        return "Custom";
    }

    return "Always";
}

} // namespace

NetObjectId NetServerReplication::IdAt(uint32 index) const noexcept {
    return index != 0 && index < slots_.Size() && slots_[index].state != SlotState::Free
               ? NetObjectId(index, slots_[index].generation)
               : NetObjectId{};
}

NetFieldMask NetServerReplication::InitialFieldsOf(const Slot& slot,
                                                   const NetObjectPart& part) const noexcept {
    NetFieldMask fields = table_->At(part.schema)->Schema().InitialFields();
    if (slot.options) {
        for (const InitialOnlyFields& entry : slot.options->initialOnly) {
            for (usize word = 0; entry.object == part.object && word < NetFieldMask::WordCount;
                 ++word) {
                fields.words[word] |= entry.fields.words[word];
            }
        }
    }

    return fields;
}

bool NetServerReplication::HasConfirmed(const Connection& connection, uint32 index) const noexcept {
    const Record* record = FindRecord(connection, index);
    const Slot& slot = slots_[index];
    return record != nullptr && slot.state == SlotState::Live &&
           record->state == NetRecordState::Present && !record->paused && !record->held &&
           record->inFlight == 0 && !record->messageInFlight && !record->blocked && !slot.touched &&
           (slot.untouched || (record->acked >= slot.revision && record->acked >= slot.structure));
}

void NetServerReplication::NoteWhyUnknown(uint32 index, uint32 connection,
                                          NetTextNotes& notes) const noexcept {
    const Slot& slot = slots_[index];
    notes.AddIf(slot.state != SlotState::Live, "the object has ended");
    if (slot.level != 0 && slot.state == SlotState::Live) {
        if (levels_->IsOpen(connection, slot.level)) {
            // 껐다가 다시 켠 것은 앞 번호의 끝이 도착한 뒤에 새 번호를 보낸다.
            notes.Next().Append("its number has not been sent there yet");
        } else {
            notes.Next().Append("its level is not open there: ");
            notes.Append(levels_->LinkTextOf(connection, slot.level));
        }
    }

    notes.AddIf(slot.filter == NetObjectFilter::OwnerOnly && slot.owner != connection,
                "owner only");
    if (slot.filter == NetObjectFilter::Spatial && slot.state == SlotState::Live) {
        const bool isJudged = interest_.IsJudged(index);
        notes.AddIf(!isJudged, "its distance has not been judged yet");
        notes.AddIf(isJudged && slot.owner != connection && !interest_.IsNear(connection, index),
                    "too far away");
    }

    if (slot.filter == NetObjectFilter::Custom && slot.state == SlotState::Live &&
        slot.owner != connection) {
        const NetFilterSet::Entry& entry = filters_.At(slot.custom);
        const bool isAllowed = IsAllowed(*ConnectionOf(connection), index);
        if (entry.filter == nullptr) {
            AppendFilterName(notes.Next().Append("no filter is registered as "), *registry_,
                             entry.name);
        } else if (!IsJudged(index)) {
            notes.Next().Append(interest_.IsHeld(index) ? "its filter waits for its place"
                                                        : "its filter has not been asked yet");
        } else if (!isAllowed) {
            AppendFilterName(notes.Next().Append("refused by filter "), *registry_, entry.name);
        }
    }

    if (!slot.group.IsNull() && !groups_.IsMember(slot.group, connection)) {
        AppendQuoted(notes.Next().Append("not in group "), groups_.Name(slot.group));
    }
}

void NetServerReplication::DescribeConnection(uint32 number, uint32 index,
                                              const NetObjectTextOptions& options,
                                              StringBuilderBase& out) const noexcept {
    const Record* record = FindRecord(*ConnectionOf(number), index);
    out.AppendFormat("  conn {}: ", ShownConnection(options, number));
    if (record == nullptr || record->state == NetRecordState::None) {
        out.Append("None");
        {
            NetTextNotes notes(out);
            NoteWhyUnknown(index, number, notes);
        }

        out.Append("\n");
        return;
    }

    out.AppendFormat("{}, sent {}, acked {}, epoch {}, in flight {}",
                     StateName(record->paused ? NetRecordState::Paused : record->state),
                     record->sent, record->acked, record->epoch, record->inFlight);
    {
        NetTextNotes notes(out);
        if (record->state == NetRecordState::Destroying) {
            notes.Next().Append(EndName(record->end));
        }

        if (record->state == NetRecordState::Binding && record->end != NotEnded) {
            notes.Next().Append("sent as ").Append(EndName(record->end));
        }

        notes.AddIf(record->initial, "the player waits for it to start");
        notes.AddIf(record->held, "held until old packets are settled");
        notes.AddIf(record->large, "large");
        notes.AddIf(record->messageInFlight, "message in flight");
        notes.AddIf(record->blocked, "blocked: too large to send");
        notes.AddIf(HasConfirmed(*ConnectionOf(number), index), "up to date");
    }

    out.Append("\n");
    rpcs_->DescribeStream(number, index, out);
}

void NetServerReplication::DescribePart(const Slot& slot, usize number,
                                        const NetObjectTextOptions& options,
                                        const NetValueContext& context,
                                        StringBuilderBase& out) const noexcept {
    const NetObjectPart& part = slot.parts[number];
    const NetSchema& schema = table_->At(part.schema)->Schema();
    out.AppendFormat("  part {} ", number);
    AppendPartName(out, registry_->Types(), schema.Name(), part.serial, part.type);
    if (slot.state == SlotState::Live && part.object.IsNull()) {
        out.Append(": removed\n");
        return;
    }

    const NetStateRef ref = StateOf(part);
    if (!ref.IsValid()) {
        out.Append(": its state is gone; the next send pass removes it\n");
        return;
    }

    const Span<const NetSchemaField> fields = schema.Fields();
    out.AppendFormat(": {} fields, ", fields.Size());
    const bool pending = store_.Creation(ref) == NetRevisionPending;
    if (pending) {
        out.Append("waits for the first send pass\n");
    } else {
        out.AppendFormat("changed at {}\n", store_.Revision(ref));
    }

    const Connection* connection = ConnectionOf(options.connection);
    const Record* record = connection != nullptr
                               ? FindRecord(*connection, static_cast<uint32>(&slot - &slots_[0]))
                               : nullptr;
    const bool known = record != nullptr && record->state != NetRecordState::None;
    const uint32 acked = known && record->state != NetRecordState::Creating ? record->acked : 0;
    // 더한 것이 확정되지 않은 부분은 모르는 것과 같다.
    const uint32 since = part.serial != 0 && store_.Creation(ref) > acked ? 0 : acked;
    const NetFieldMask visible = connection != nullptr
                                     ? VisibleFields(options.connection, slot, part, schema, true)
                                     : NetFieldMask{};
    const NetAudience audience = connection != nullptr && slot.controller == options.connection
                                     ? NetAudience::Controller
                                     : NetAudience::Observer;
    // 끝낸 객체의 마지막 상태에는 견줄 객체도 표시도 없다.
    const bool live = !part.last.IsValid();
    NetValueContext own = WithReferences(context);
    own.stats = nullptr;
    const NetFieldMask unmarked = live ? capture_.UnmarkedFields(ref, own) : NetFieldMask{};
    const NetFieldMask lost = live ? capture_.FieldsWithoutTarget(ref) : NetFieldMask{};
    const NetFieldMask initial = InitialFieldsOf(slot, part);
    NetFieldMask closed;
    if (slot.options) {
        for (const ClosedFields& entry : slot.options->closed) {
            closed = entry.object == part.object ? entry.fields : closed;
        }
    }

    for (usize field = 0; field < fields.Size(); ++field) {
        const uint32 revision = store_.FieldRevisions(ref)[field];
        const bool seen = visible.Test(field);
        const bool missing = seen && (since == 0 || revision > since);
        out.AppendFormat("  {}{}{} {} = ", seen ? "*" : " ", missing ? "+" : " ", field,
                         fields[field].name);
        if (auto written = schema.DescribeValue(field, store_.State(ref), audience,
                                                sumReferences_.Get(), {}, out);
            !written) {
            return; // out이 실패를 기억한다
        }

        out.AppendFormat(" @{}", revision);
        {
            NetTextNotes notes(out);
            notes.AddIf(closed.Test(field), "closed");
            notes.AddIf(initial.Test(field), "initial only");
            if (const uint8 group = fields[field].group; group != NetSchemaField::NoGroup) {
                NetGroupId sentTo;
                if (slot.options) {
                    for (const FieldGroup& entry : slot.options->fieldGroups) {
                        sentTo = entry.schema == part.schema && entry.number == group ? entry.group
                                                                                      : sentTo;
                    }
                }

                notes.Next().Append("group ").Append(schema.Groups()[group].View()).Append(" ");
                if (sentTo.IsNull()) {
                    out.Append("not set");
                } else {
                    AppendQuoted(out, groups_.Name(sentTo));
                }
            }

            notes.AddIf(!pending && store_.DirtyFields(ref).Test(field), "dirty");
            notes.AddIf(unmarked.Test(field), "changed without being marked");
            notes.AddIf(lost.Test(field), "refers to an object that is not replicated");
        }

        out.Append("\n");
    }
}

Result<void> NetServerReplication::DescribeObject(NetObjectId id,
                                                  const NetObjectTextOptions& options,
                                                  const NetValueContext& context,
                                                  StringBuilderBase& out) const noexcept {
    const uint32 index = id.Index();
    if (id.IsNull() || !(IdAt(index) == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Slot& slot = slots_[index];
    AppendObjectId(out, id);
    if (!slot.parts.IsEmpty()) {
        const NetObjectPart& root = slot.parts[0];
        out.Append(" ");
        AppendPartName(out, registry_->Types(), table_->At(root.schema)->Schema().Name(), 0,
                       root.type);
    }

    if (!options.label.IsEmpty()) {
        AppendQuoted(out.Append(" "), options.label);
    }

    out.AppendFormat(" server, pass {}\n", revision_);
    if (slot.state == SlotState::Dying) {
        out.AppendFormat("  ended; {} connections have not confirmed it\n", slot.knownBy);
    } else if (slot.state == SlotState::Held) {
        out.Append("  not replicated; its level keeps the number\n");
    } else {
        out.AppendFormat("  filter {}, keep out of scope {}, required {}, owner {}, controller {}, "
                         "group ",
                         FilterName(slot.filter), YesNo(slot.keepWhenOutOfScope),
                         RequiredName(slot.required), ShownConnection(options, slot.owner),
                         ShownConnection(options, slot.controller));
        if (slot.group.IsNull()) {
            out.Append("-\n");
        } else {
            AppendQuoted(out, groups_.Name(slot.group));
            out.Append("\n");
        }

        if (slot.filter == NetObjectFilter::Custom) {
            AppendFilterName(out.Append("  filter name "), *registry_,
                             filters_.At(slot.custom).name);
            out.AppendFormat(", filter data {}", slot.customData);
            if (!(slot.judgeAs == id)) {
                AppendObjectId(out.Append(", judged as "), slot.judgeAs);
            }

            out.Append("\n");
        }
    }

    if (slot.origin) {
        AppendOrigin(out, slot.origin->Get());
    }

    if (slot.state == SlotState::Stopping) {
        out.AppendFormat("  replication stopped; {} connections still need the last values\n",
                         slot.knownBy);
    }

    if (slot.state == SlotState::Live) {
        levels_->DescribeMember(index, out);
    }

    for (usize number = 0; number < slot.parts.Size() && !out.HasFailed(); ++number) {
        DescribePart(slot, number, options, context, out);
    }

    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1] && (options.connection == 0 || options.connection == number)) {
            DescribeConnection(number, index, options, out);
        }
    }

    return out.Status();
}

Result<void> NetServerReplication::DescribeState(uint32 connection, uint32 shownConnection,
                                                 StringBuilderBase& out) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    out.AppendFormat("server, connection {}\nrevision {}, server tick {}, {} objects\n",
                     shownConnection, revision_, serverTick_, liveCount_);
    out.Append("not confirmed:");
    bool any = false;
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        const Record* record = FindRecord(*target, index);
        if (record != nullptr && record->state != NetRecordState::None &&
            !HasConfirmed(*target, index)) {
            AppendObjectId(out.Append(" "), NetObjectId(index, slots_[index].generation));
            any = true;
        }
    }

    out.Append(any ? "\n" : " none\n");
    for (uint32 index = 1; index < slots_.Size() && !out.HasFailed(); ++index) {
        if (!HasConfirmed(*target, index)) {
            continue;
        }

        const Slot& slot = slots_[index];
        const bool controlling = slot.controller == connection;
        AppendStateObject(out, NetObjectId(index, slot.generation),
                          table_->At(slot.parts[0].schema)->Schema().Name(),
                          slot.owner == connection, controlling);
        if (slot.untouched) {
            out.Append(StateAsPlaced);
            continue;
        }

        for (usize number = 0; number < slot.parts.Size(); ++number) {
            const NetObjectPart& part = slot.parts[number];
            const NetStateRef ref = StateOf(part);
            if (part.object.IsNull() || !ref.IsValid()) {
                continue;
            }

            const NetSchema& schema = table_->At(part.schema)->Schema();
            AppendStatePart(
                out, NetStatePart{.number = number,
                                  .serial = part.serial,
                                  .type = part.type,
                                  .schema = &schema,
                                  .state = store_.State(ref),
                                  .fields = VisibleFields(connection, slot, part, schema, true),
                                  .initial = InitialFieldsOf(slot, part),
                                  .audience =
                                      controlling ? NetAudience::Controller : NetAudience::Observer,
                                  .references = sumReferences_.Get()});
        }
    }

    return out.Status();
}

void NetServerReplication::SetTrafficDetail(bool detailed) noexcept {
    if (meter_) {
        meter_->SetDetailed(detailed);
    }
}

void NetServerReplication::AdvanceTraffic(uint64 nowNs) noexcept {
    if (meter_) {
        meter_->Advance(nowNs, traffic_.View());
    }
}

Result<void> NetServerReplication::DescribeTraffic(NetTrafficView view, uint32 connection,
                                                   StringBuilderBase& out) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (!meter_ || (connection != 0 && target == nullptr)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return meter_->Describe(view, target != nullptr ? target->serial : 0, *table_, out);
}

} // namespace rocks::net
