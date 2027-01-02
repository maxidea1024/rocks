#include "NetReplicationLog.h"
#include "NetRpcWire.h"
#include "NetServerReferences.h"
#include "NetStateWire.h"
#include "NetStateWriter.h"
#include "NetSumReferences.h"
#include "NetTrafficMeter.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <NetReplication/NetStateNotes.h>
#include <NetTransport/NetReliableChannel.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>

// NetServerReplication의 보내는 절반이다: 송신 패스, 레코드 쓰기, 결말. 패킷에 무엇을 어떤 차례로
// 싣는지는 NetServerReplicationPack.cpp에, 등록과 범위는 NetServerReplication.cpp에 있다.
namespace rocks::net {

namespace {

NetFieldMask Without(NetFieldMask mask, const NetFieldMask& removed) noexcept {
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        mask.words[word] &= ~removed.words[word];
    }

    return mask;
}

NetFieldMask Join(NetFieldMask mask, const NetFieldMask& added) noexcept {
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        mask.words[word] |= added.words[word];
    }

    return mask;
}

void CountDeferred(const NetValueContext& context) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(StatReplDeferred);
    }
}

} // namespace

Result<void> NetServerReplication::BeginPass(uint32 serverTick, const NetValueContext& context,
                                             NetJobRunner* jobs) noexcept {
    RequireNotSending();
    if (revision_ + 1 >= NetRevisionPending) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    ReleasePages();
    // 가리키던 필드가 이번 패스에 null이 되도록 담기 전에 한다.
    DropLostObjects(revision_ + 1);
    references_->RefreshPlaced(capture_);
    EnterStage(NetStage::SendCapture);
    // 중간에 실패해도 그 앞의 객체는 이 순번으로 담겼다. 순번을 쓴 것으로 치고 담긴 것을 보낸다.
    const auto captured = capture_.Capture(++revision_, WithReferences(context), jobs);
    if (stages_ != nullptr) {
        stages_->NoteWork(NetStage::SendCapture, capture_.LastResult().work);
    }

    EnterStage(NetStage::SendApply);
    serverTick_ = serverTick;
    for (const NetStateRef ref : capture_.Changed()) {
        const uint32 index = indexOf_[store_.Object(ref).slot];
        NoteChanged(index, ref);
        slots_[index].revision = revision_;
    }

    // 처음 상태를 담지 못하고 파괴된 부분이다. 두면 루트가 회수될 때까지 나가지 못한다.
    DropLostObjects(revision_);
    ConfirmUntouched();
    RefreshChanged(jobs);
    ApplyTouched();
    SwitchInitialOnly();
    if (context.stats != nullptr) {
        context.stats->Set(StatReplSlotsAwaitingReuse, static_cast<double>(awaitingCount_));
        context.stats->Set(StatReplUntouchedObjects, static_cast<double>(untouchedCount_));
        context.stats->Set(StatReplTokens, static_cast<double>(references_->TokenCount()));
        context.stats->Set(StatReplPlacedNames,
                           static_cast<double>(references_->PlacedNames().Count()));
        levels_->ReportStats(*context.stats);
    }

    return captured ? Result<void>::Success() : Result<void>::Failure(captured.Error());
}

// 객체의 대부분은 어느 연결에도 가지 않는다. 레코드가 없으면 Refresh가 바꾸는 것도 없으므로 두
// bitmap이 겹치는 것만 본다.
//
// 한 연결의 것은 그 연결의 레코드, 보낼 것, RPC의 흐름만 고치므로 연결로 나눈다. 객체의 자리는
// 읽기만 한다.
void NetServerReplication::RefreshChanged(NetJobRunner* jobs) noexcept {
    if (capture_.Changed().IsEmpty()) {
        return;
    }

    for (const NetStateRef ref : capture_.Changed()) {
        const uint32 index = indexOf_[store_.Object(ref).slot];
        changedObjects_[index / WordBits] |= uint64{1} << (index % WordBits);
    }

    // 자리를 늘리다 실패했으면 두 bitmap의 크기가 다르다. 둘 다 담는 것은 slots_의 자리까지다.
    const usize words = (slots_.Size() + WordBits - 1) / WordBits;
    NetJobRunner alone;
    NetJobRunner& runner = jobs != nullptr ? *jobs : alone;
    const NetServerReplication& self = *this;
    runner.Run(connections_.Size(), [&self, words](usize at, uint32) noexcept {
        Connection* connection = self.connections_[at].Get();
        if (connection == nullptr) {
            return;
        }

        connection->claim.Take("Two jobs of one send refreshed the same connection");
        for (usize word = 0; word < words; ++word) {
            for (uint64 bits = connection->known[word] & self.changedObjects_[word]; bits != 0;
                 bits &= bits - 1) {
                self.Refresh(*connection, static_cast<uint32>(word * WordBits) +
                                              platform::PlatformMath::CountTrailingZeros64(bits));
            }
        }
    });
    if (stages_ != nullptr) {
        stages_->NoteWork(NetStage::SendApply, runner.LastTimes());
    }

    for (uint64& word : changedObjects_) {
        word = 0;
    }
}

// 등록을 풀지 않고 회수되었거나, 첫 패스 전에 파괴 요청됐거나, 타입을 다시 읽지 못해 복제가 멈춘
// 객체다. 모든 연결이 확정한 객체는 다시 쓸 일이 없으므로 레코드를 쓰면서 알아채기를 기다릴 수
// 없다.
void NetServerReplication::DropLostObjects(uint32 revision) noexcept {
    const uint32 lost = capture_.LostCount();
    if (lost == lostSeen_) {
        return;
    }

    lostSeen_ = lost;
    // 알릴 까닭이다. 파괴 요청만 받은 객체는 등록을 풀 때가 아직 남아 있으므로 잘못이 아니다. GC가
    // 버리기로 했으면 파괴를 요청했더라도 등록을 풀 때를 놓친 것이다.
    const auto mistake = [&](ObjectHandle object) noexcept {
        const auto life = registry_->InspectLifecycle(access_, object);
        return life && life.Value() == ObjectLifecycle::DestroyRequested ? StringView()
               : life && life.Value() == ObjectLifecycle::Alive
                   ? StringView("its state could not be read")
                   : StringView("it disappeared without being unregistered");
    };
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        const Slot& slot = slots_[index];
        if (slot.state != SlotState::Live) {
            continue;
        }

        if (!StateOf(slot.parts[0]).IsValid()) {
            NoteLost();
            if (const StringView why = mistake(slot.parts[0].object); !why.IsEmpty()) {
                Log::Error(LogNetRepl, "Object {Index} of {Type} is no longer replicated: {Reason}",
                           index, table_->At(slot.parts[0].schema)->Schema().Name(), why);
            }

            Unregister(NetObjectId(index, slot.generation));
            continue;
        }

        for (usize number = slot.parts.Size(); --number != 0;) {
            const NetObjectPart& part = slot.parts[number];
            if (part.object.IsNull() || StateOf(part).IsValid()) {
                continue;
            }

            NoteLost();
            if (const StringView why = mistake(part.object); !why.IsEmpty()) {
                Log::Error(LogNetRepl,
                           "Subobject {Number} of {Type} of object {Index} is no longer "
                           "replicated: {Reason}",
                           number, table_->At(part.schema)->Schema().Name(), index, why);
            }

            DropSubobject(index, number, revision);
        }
    }
}

// 값이 바뀌지 않았어도 다시 보내야 하는 객체다: subobject를 뺐거나 필드를 켰다.
void NetServerReplication::ApplyTouched() noexcept {
    for (const uint32 index : touched_) {
        Slot& slot = slots_[index];
        slot.touched = false;
        if (slot.state != SlotState::Live) {
            continue;
        }

        slot.revision = revision_;
        OpenFields(slot, revision_);
        for (const UniquePtr<Connection>& connection : connections_) {
            if (connection) {
                Refresh(*connection, index);
            }
        }
    }

    touched_.Clear();
}

void NetServerReplication::OpenFields(Slot& slot, uint32 revision) noexcept {
    if (!slot.options) {
        return;
    }

    Array<ClosedFields>& closed = slot.options->closed;
    for (usize entry = closed.Size(); entry-- != 0;) {
        ClosedFields& fields = closed[entry];
        for (const NetObjectPart& part : slot.parts) {
            const NetStateRef ref = part.object == fields.object ? StateOf(part) : NetStateRef{};
            if (!ref.IsValid()) {
                continue;
            }

            // 첫 패스를 기다리는 객체는 어차피 모두 보낸다.
            const bool fresh = store_.Creation(ref) == NetRevisionPending;
            const NetSchema& schema = store_.Type(ref)->Schema();
            for (usize field = 0; field < schema.Fields().Size(); ++field) {
                if (!fields.opening.Test(field)) {
                    continue;
                }

                if (!fresh) {
                    // 닫힌 동안의 변경을 받지 못한 연결이 원소 몇 개만 받지 않게 한다.
                    schema.ResendWhole(field, store_.State(ref), revision);
                    store_.SetFieldRevision(ref, field, revision);
                    slot.revision = revision;
                }

                fields.fields.Clear(field);
                fields.opening.Clear(field);
            }
        }

        if (fields.fields.IsEmpty()) {
            (void)closed.TryRemoveAtSwap(entry);
        }
    }
}

// 이 연결에 보이는 변화가 없다. 결말을 기다리는 것도 없으면 지금 순번까지 확인한 것과 같다.
void NetServerReplication::SettleNothing(Connection& connection, uint32 index) const noexcept {
    Record& record = RecordOf(connection, index);
    record.large = false;
    if (record.inFlight == 0 && !record.messageInFlight) {
        record.sent = revision_;
        record.acked = revision_;
        ClearBlocked(connection, index);
        EndInitial(connection, record);
    }

    SetPending(connection, index, false);
    Refresh(connection, index);
}

NetStateRef NetServerReplication::StateOf(const NetObjectPart& part) const noexcept {
    return part.last.IsValid() ? part.last : capture_.Find(part.object);
}

// 이 연결에 보이는 필드다. first면 InitialOnly도 든다.
NetFieldMask NetServerReplication::VisibleFields(uint32 number, const Slot& slot,
                                                 const NetObjectPart& part, const NetSchema& schema,
                                                 bool first) const noexcept {
    NetFieldMask fields = slot.owner == number ? schema.OwnerFields() : schema.OtherFields();
    if (first) {
        fields = Join(fields, schema.InitialFields());
    }

    for (usize group = 0; group < schema.Groups().Size(); ++group) {
        bool member = false;
        if (slot.options) {
            for (const FieldGroup& entry : slot.options->fieldGroups) {
                member = member || (entry.schema == part.schema && entry.number == group &&
                                    groups_.IsMember(entry.group, number));
            }
        }

        fields = member ? fields : Without(fields, schema.GroupFields(group));
    }

    if (slot.options) {
        for (const ClosedFields& closed : slot.options->closed) {
            fields = closed.object == part.object ? Without(fields, closed.fields) : fields;
        }

        for (const InitialOnlyFields& entry : slot.options->initialOnly) {
            const bool applies =
                entry.object == part.object && !first &&
                (entry.who == NetInitialOnlyFor::Everyone || slot.controller == number);
            fields = applies ? Without(fields, entry.fields) : fields;
        }
    }

    return fields;
}

bool NetServerReplication::IsWritable(const Slot& slot) const noexcept {
    for (const NetObjectPart& part : slot.parts) {
        // 이 패스를 연 뒤에 회수됐으면 다음 패스가 정리한다.
        const NetStateRef ref = part.object.IsNull() ? NetStateRef{} : StateOf(part);
        if (!part.object.IsNull() &&
            (!ref.IsValid() || store_.Creation(ref) == NetRevisionPending)) {
            return false;
        }
    }

    return true;
}

bool NetServerReplication::AreAllWritable() const noexcept {
    return store_.PendingCreations() == 0 && capture_.LostCount() == lostSeen_;
}

NetServerReplication::WriteOutcome
NetServerReplication::WriteRecord(NetStateWriter& writer, Connection& connection,
                                  const Record& record, uint32 index, NetBitWriter& bits,
                                  RpcSpace& rpcs, const NetValueContext& context) const noexcept {
    writer.delta = {};
    const Slot& slot = slots_[index];
    if (record.state == NetRecordState::Destroying) {
        bits.WriteBits(static_cast<uint8>(NetRecordKind::Destroy), NetRecordKindBits);
        bits.WriteBits(index, indexBits_);
        bits.WriteBits(record.end, NetRecordEndBits);
        rpcs_->WriteSealed(connection.number, index, connection.streams[index], bits);
        return bits.HasOverflowed() ? WriteOutcome::Full : WriteOutcome::Written;
    }

    // 거의 모든 패스에서 모두 담았으므로 객체의 부분을 훑지 않는다.
    if (!AreAllWritable() && !IsWritable(slot)) {
        return WriteOutcome::NotReady;
    }

#if ROCKS_BUILD_DEBUG
    if (!IsWritable(slot)) {
        platform::Fatal("NetServerReplication said that every object is writable but one is not");
    }
#endif

    const bool create = record.state == NetRecordState::Creating;
    bits.WriteBits(static_cast<uint8>(create ? NetRecordKind::Create : NetRecordKind::Update),
                   NetRecordKindBits);
    bits.WriteBits(index, indexBits_);
    NetRecordGuardWriter guard(bits, recordGuards_);
    const WriteOutcome outcome =
        WriteObject(writer, connection, record, index, create, bits, context);
    if (rpcs.wanted && outcome == WriteOutcome::Written && !bits.HasOverflowed()) {
        // 이 레코드가 정의한 번호도 장부의 자리를 쓴다.
        const usize definitions = writer.tokens.RecordDefinitions().Size();
        const usize items = rpcs.items > definitions ? rpcs.items - definitions : 0;
        const uint32 tail = 1 + (recordGuards_ ? NetRecordGuardWriter::TailBits : 0);
        const NetRpcOutbox::Batch batch =
            rpcs_->Write(connection.number, index, bits, items, tail, rpcs.maxBits, writer.calls);
        rpcs.count = batch.count;
        rpcs.bits = batch.bits;
        rpcs.isCut = batch.isCut;
        rpcs.left = batch.left;
        rpcs.headLeft = batch.headLeft;
        rpcs.isHeadLeft =
            batch.headLeft || batch.isUnreliableLeft || (batch.left && batch.count == 0);
    }

    bits.WriteBool(false); // RPC의 끝
    guard.Finish();
    return outcome == WriteOutcome::Written && bits.HasOverflowed() ? WriteOutcome::Full : outcome;
}

NetServerReplication::WrittenPart NetServerReplication::PartToWrite(uint32 number, const Slot& slot,
                                                                    const NetObjectPart& part,
                                                                    const Record& record,
                                                                    bool create) const noexcept {
    const NetStateRef state = StateOf(part);
    const NetSchema& schema = store_.Type(state)->Schema();
    // 더한 것이 확정되지 않은 부분은 처음부터 싣는다. 잃은 레코드에만 그 부분이 있었을 수 있다.
    const bool isUnknown = create || (part.serial != 0 && store_.Creation(state) > record.acked);
    const uint32 since = isUnknown ? 0 : record.sent;
    // 예측하는 클라이언트는 한 tick의 상태를 통째로 견준다. 어느 레코드 하나만 받아도 완전하게,
    // 확정되지 않은 것을 모두 싣는다. 이 패스에 이미 썼으면 되풀이하지 않는다.
    const bool isRepeating = slot.controller == number && record.sent != revision_;
    const uint32 repeatedSince =
        isUnknown ? 0 : (isRepeating && record.acked < since ? record.acked : since);
    const NetFieldMask& repeated = schema.PredictedFields();
    NetFieldMask fields = VisibleFields(number, slot, part, schema, since == 0);
    if (!create) {
        const Span<const uint32> revisions = store_.FieldRevisions(state);
        for (usize field = 0; field < revisions.Size(); ++field) {
            if (revisions[field] <= (repeated.Test(field) ? repeatedSince : since)) {
                fields.Clear(field);
            }
        }
    }

    return WrittenPart{.state = state,
                       .schema = &schema,
                       .fields = fields,
                       .since = since,
                       .acked = isUnknown ? 0 : record.acked,
                       .repeated = repeated,
                       .repeatedSince = repeatedSince};
}

bool NetServerReplication::HasUnconfirmed(const Connection& connection, const Record& record,
                                          uint32 index) const noexcept {
    const Slot& slot = slots_[index];
    if (slot.structure > record.acked) {
        return true;
    }

    for (const NetObjectPart& part : slot.parts) {
        const NetStateRef state = part.object.IsNull() ? NetStateRef{} : StateOf(part);
        if (!state.IsValid()) {
            continue;
        }

        const NetSchema& schema = store_.Type(state)->Schema();
        if (schema.PredictedFields().IsEmpty()) {
            continue;
        }

        const NetFieldMask visible =
            VisibleFields(connection.number, slot, part, schema, record.acked == 0);
        const Span<const uint32> revisions = store_.FieldRevisions(state);
        for (usize field = 0; field < revisions.Size(); ++field) {
            if (revisions[field] > record.acked && schema.PredictedFields().Test(field) &&
                visible.Test(field)) {
                return true;
            }
        }
    }

    return false;
}

uint64 NetServerReplication::UnitsToWrite(const WrittenPart& part, uint32 field,
                                          DeltaCounts& counts) const noexcept {
    const NetSchemaField& schemaField = part.schema->Fields()[field];
    if (schemaField.unitCount == 0) {
        return 0;
    }

    uint64 units = schemaField.Units();
    if (part.acked != 0 && sendTable_.Settings().leavesOutKnownMembers) {
        // 보낸 것(since)과 견주면 안 된다. 앞 레코드를 잃고 이것만 오면 새 위치와 옛 회전이 섞인
        // 값이 된다. 확정되지 않은 단위는 확정될 때까지 다시 싣는다.
        const Span<const uint32> revisions = store_.UnitRevisions(part.state, field);
        for (usize unit = 0; unit < revisions.Size(); ++unit) {
            units &= revisions[unit] > part.acked ? NetAllUnits : ~(uint64{1} << unit);
        }
    }

    const uint32 skipped = schemaField.unitCount - platform::PlatformMath::PopCount64(units);
    ++(skipped == 0 ? counts.whole : counts.partial);
    counts.unitsSkipped += skipped;
    return units;
}

NetServerReplication::WriteOutcome NetServerReplication::WriteObject(
    NetStateWriter& writer, Connection& connection, const Record& record, uint32 index, bool create,
    NetBitWriter& bits, const NetValueContext& context) const noexcept {
    const uint32 number = connection.number;
    const Slot& slot = slots_[index];
    const bool controlling = slot.controller == number;
    const NetAudience audience = controlling ? NetAudience::Controller : NetAudience::Observer;
    const auto partCount = static_cast<uint32>(slot.parts.Size());
    NetFieldMask parts;
    for (uint32 at = 0; at < partCount; ++at) {
        if (slot.parts[at].object.IsNull()) {
            continue;
        }

        writer.parts[at] = PartToWrite(number, slot, slot.parts[at], record, create);
        if (create || !writer.parts[at].fields.IsEmpty()) {
            parts.Set(at);
        }
    }

    if (create) {
        bits.WriteBits(slot.generation, NetObjectId::GenerationBits);
        bits.WriteBits(connection.streams[index], NetRpcStreamBits);
        bits.WriteBool(slot.owner == number);
        bits.WriteBool(controlling);
        bits.WriteBool(static_cast<bool>(slot.origin));
        if (slot.origin) {
            writer.tokens.WriteOrigin(bits, slot.origin->Get());
        }

        bits.WriteBounded(slot.baseParts - 1u, NetMaxObjectParts - 1);
        bool changed = partCount != slot.baseParts;
        for (uint32 part = 0; part < partCount; ++part) {
            if (part < slot.baseParts) {
                bits.WriteBounded(slot.parts[part].schema, table_->Count() - 1);
                changed = changed || slot.parts[part].object.IsNull();
            }
        }

        bits.WriteBool(changed);
        if (changed) {
            WriteStructure(slot, bits);
        }
    } else {
        // 역할과 구성은 확정될 때까지 레코드마다 싣는다. 받는 쪽이 이것으로 뒤를 읽으므로 앞
        // 레코드의 도착에 기대지 않는다.
        const bool role = CarriesRole(record);
        // 레벨에 놓인 객체는 생성 레코드가 없다. 등록할 때 이미 없던 부분을 처음에 알린다.
        const bool structure = slot.structure > record.acked || (role && LacksBasePart(slot));
        // 합을 싣는 동안에는 빈 갱신도 보낸다. 받는 쪽이 어디까지 받았는지를 이어서 알아야 한다.
        if (parts.IsEmpty() && !role && !structure && !record.rpcs && checksumInterval_ == 0) {
            return WriteOutcome::Nothing;
        }

        bits.WriteBool(role || structure);
        if (role || structure) {
            bits.WriteBool(role);
            if (role) {
                bits.WriteBits(connection.streams[index], NetRpcStreamBits);
                bits.WriteBool(slot.owner == number);
                bits.WriteBool(controlling);
            }

            bits.WriteBool(structure);
            if (structure) {
                WriteStructure(slot, bits);
            }
        }

        if (partCount > 1) {
            WriteFieldMask(bits, parts, partCount);
        }
    }

    for (uint32 at = 0; at < partCount; ++at) {
        // 부분이 하나인 갱신은 부분의 mask가 없으므로 필드가 없어도 mask를 싣는다.
        if (!parts.Test(at) && (create || partCount > 1)) {
            continue;
        }

        const WrittenPart& part = writer.parts[at];
        const auto count = static_cast<uint32>(part.schema->Fields().Size());
        if (count == 0) {
            continue;
        }

        WriteFieldMask(bits, part.fields, count);
        for (uint32 field = 0; field < count && !bits.HasOverflowed(); ++field) {
            if (part.fields.Test(field)) {
                const usize start = bits.BitPosition();
                if (create) {
                    part.schema->WriteSince(field, store_.State(part.state), part.since, bits,
                                            audience, context);
                } else {
                    part.schema->WriteUpdate(field, store_.State(part.state),
                                             UnitsToWrite(part, field, writer.delta),
                                             part.SinceOf(field), bits, audience, context);
                }

                const NetObjectPart& place = slot.parts[at];
                connection.traffic.AddField(
                    {.schema = place.schema,
                     .field = field,
                     .part = place.serial != 0 ? NetObjectReference::AddedPart + place.serial : at,
                     .start = static_cast<uint32>(start),
                     .bits = static_cast<uint32>(bits.BitPosition() - start)});
            }
        }
    }

    if (checksumInterval_ != 0 && !bits.HasOverflowed()) {
        if (!create) {
            bits.WriteBits(record.sent, NetRecordSumBits);
        }

        bits.WriteBits(record.epoch, NetRecordEpochBits);
        // RPC만 있는 레코드에는 가장 큰 RPC도 들어가야 한다.
        WriteSums(writer, connection, slot, create || !parts.IsEmpty() || !record.rpcs, bits);
    }

    return WriteOutcome::Written;
}

bool NetServerReplication::LacksBasePart(const Slot& slot) noexcept {
    for (uint32 part = 1; slot.level != 0 && part < slot.baseParts; ++part) {
        if (slot.parts[part].object.IsNull()) {
            return true;
        }
    }

    return false;
}

// 등록 때의 부분 가운데 빠진 것과, 실행 중에 더한 것 전부다. 받는 쪽은 여기에 없는 것을 지운다.
void NetServerReplication::WriteStructure(const Slot& slot, NetBitWriter& writer) const noexcept {
    const uint32 base = slot.baseParts;
    if (base > 1) {
        NetFieldMask removed;
        for (uint32 part = 1; part < base; ++part) {
            if (slot.parts[part].object.IsNull()) {
                removed.Set(part - 1);
            }
        }

        writer.WriteBool(!removed.IsEmpty());
        if (!removed.IsEmpty()) {
            WriteFieldMask(writer, removed, base - 1);
        }
    }

    const auto partCount = static_cast<uint32>(slot.parts.Size());
    writer.WriteBounded(partCount - base, NetMaxObjectParts - base);
    for (uint32 part = base; part < partCount; ++part) {
        writer.WriteBits(slot.parts[part].serial, NetPartSerialBits);
        writer.WriteBounded(slot.parts[part].schema, table_->Count() - 1);
        const TypeId type = OwnTypeOf(slot, slot.parts[part].object);
        writer.WriteBool(type != TypeId{});
        if (type != TypeId{}) {
            writer.WriteBits(type.high, NetMaxFieldBits);
            writer.WriteBits(type.low, NetMaxFieldBits);
        }
    }
}

// 갱신에 실릴 수 있는 필드의 합이다. 받는 쪽은 보이는 필드를 모르므로 mask도 싣는다.
void NetServerReplication::WriteSums(NetStateWriter& writer, Connection& connection,
                                     const Slot& slot, bool allowed,
                                     NetBitWriter& bits) const noexcept {
    const uint32 number = connection.number;
    const NetValueContext context{.references = &writer.sumReferences};
    const NetAudience audience =
        slot.controller == number ? NetAudience::Controller : NetAudience::Observer;
    const NetBitMark mark = bits.Mark();
    const bool wanted = allowed && ++connection.checksumCount % checksumInterval_ == 0;
    bits.WriteBool(wanted);
    for (const NetObjectPart& part : slot.parts) {
        if (!wanted || part.object.IsNull()) {
            continue;
        }

        const NetStateRef ref = StateOf(part);
        const NetSchema& schema = store_.Type(ref)->Schema();
        const auto count = static_cast<uint32>(schema.Fields().Size());
        if (count == 0) {
            continue;
        }

        const NetFieldMask fields = VisibleFields(number, slot, part, schema, false);
        const auto sum =
            SumFields(schema, store_.State(ref), fields, audience, context, writer.sums);
        if (!sum) {
            bits.RollBack(mark);
            bits.WriteBool(false);
            return;
        }

        WriteFieldMask(bits, fields, count);
        bits.WriteBits(sum.Value(), NetRecordSumBits);
    }
}

void NetServerReplication::CommitWritten(NetStateWriter& writer, Connection& connection,
                                         const NetValueContext& context) const noexcept {
    rpcs_->CommitWritten(connection.number, writer.calls,
                         {.rpcs = &writer.sentCalls, .stats = context.stats});
    for (const Written& written : writer.records) {
        CommitRecord(writer, connection, written, context);
    }

    connection.traffic.DropFields(0);
}

void NetServerReplication::CommitRecord(NetStateWriter& writer, Connection& connection,
                                        const Written& written,
                                        const NetValueContext& context) const noexcept {
    const uint32 index = written.index;
    Record& record = RecordOf(connection, index);
    record.sent = revision_;
    record.everSent = true;
    const bool tellsStream =
        record.state == NetRecordState::Destroying
            ? rpcs_->CommitSealed(connection.number, index,
                                  {.rpcs = &writer.sentCalls, .stats = context.stats})
            : CarriesRole(record);
    record.streamSent = record.streamSent || tellsStream;
    record.large = false;
    ++record.inFlight;
    ++record.outstanding;
    ++connection.outstanding;
    ClearBlocked(connection, index);
    const bool isLeft = CanSend(record, index); // RPC가 남았을 수 있다
    SetPending(connection, index, isLeft);
    if (isLeft) {
        // 남은 것은 이제부터 기다린다. 두면 패스마다 실리면서 점수만 오른다.
        connection.pages.Find(index)->waitingSince[index % NetRecordPageSlots] =
            static_cast<uint16>(revision_);
    }

    if (const Slot& slot = slots_[index];
        slot.state != SlotState::Dying && record.state != NetRecordState::Destroying) {
        NetSchemaTraffic& traffic = writer.traffic[slot.parts[0].schema];
        writer.hasTraffic = true;
        ++traffic.records;
        traffic.creates += record.state == NetRecordState::Creating ? 1 : 0;
        traffic.bits += written.bits;
        connection.traffic.Commit({.connection = connection.serial,
                                   .object = NetObjectId(index, slot.generation),
                                   .schema = slot.parts[0].schema,
                                   .bits = written.bits,
                                   .create = record.state == NetRecordState::Creating},
                                  written.fieldsEnd);
    }

    if (context.stats != nullptr) {
        context.stats->Add(StatReplRecordsSent);
        context.stats->Add(StatDeltaPartial, written.delta.partial);
        context.stats->Add(StatDeltaWhole, written.delta.whole);
        context.stats->Add(StatDeltaUnitsSkipped, written.delta.unitsSkipped);
    }
}

void NetServerReplication::TakeStats(NetStateWriter& writer, NetStatBlock* stats) noexcept {
    if (stats != nullptr) {
        stats->Take(writer.stats);
    } else {
        writer.stats.Clear();
    }
}

void NetServerReplication::TakeCounts(NetStateWriter& writer) noexcept {
    for (usize schema = 0; writer.hasTraffic && schema < writer.traffic.Size(); ++schema) {
        NetSchemaTraffic& total = traffic_[schema];
        NetSchemaTraffic& own = writer.traffic[schema];
        total.records += own.records;
        total.creates += own.creates;
        total.bits += own.bits;
        own = {};
    }

    writer.hasTraffic = false;
    rpcMeter_.Take(writer.sentCalls);
}

void NetServerReplication::TakeNotes(Connection& connection) noexcept {
    meter_->Take(connection.traffic);
    if (connection.oddWeight != 0 && !isWeightTold_) {
        isWeightTold_ = true;
        Log::Error(LogNetRepl,
                   "The NetPrioritizer gave object {Index} of {Type} a weight that is not finite; "
                   "the engine's own weight is used",
                   connection.oddWeight, table_->At(connection.oddWeightSchema)->Schema().Name());
    }

    connection.oddWeight = 0;
}

void NetServerReplication::SendLarge(uint32 connection, NetMessageSender& sender,
                                     const NetValueContext& context) noexcept {
    // sender가 연결을 뺄 수 있으므로 부른 뒤마다 다시 찾는다.
    Connection* target = ConnectionOf(connection);
    bool stateWaits = false;
    if (target != nullptr && target->stateTurn) {
        const usize sent = SendLargeRecords(connection, sender, context);
        target = ConnectionOf(connection);
        stateWaits = target != nullptr && sent == 0 && target->waitingBytes != 0;
        if (stateWaits && target->waitingBytes > sender.MessageRoom().now) {
            return; // RPC를 넣으면 이만한 자리가 끝없이 나지 않는다
        }

        // 자리는 있고 제 앞의 메시지가 도착하기를 기다리면 그동안 RPC가 쓴다. 차례는 남긴다.
        if (target != nullptr) {
            target->stateTurn = stateWaits;
        }
    }

    const NetRpcMessagesSent calls = rpcs_->SendMessages(connection, sender);
    TakeCounts(*largeWriter_);
    // RPC가 자리를 기다리는 동안에는 레코드를 넣지 않는다. 까닭은 위와 같다.
    if (!calls.waiting && !stateWaits) {
        (void)SendLargeRecords(connection, sender, context);
    }

    target = ConnectionOf(connection);
    if (target != nullptr && calls.sent != 0 && (calls.waiting || target->waitingBytes != 0)) {
        target->stateTurn = true;
    }
}

usize NetServerReplication::SendLargeRecords(uint32 connection, NetMessageSender& sender,
                                             const NetValueContext& given) noexcept {
    RequireNotSending();
    Connection* target = ConnectionOf(connection);
    if (target == nullptr || revision_ == 0 || HasFailed(connection)) {
        return 0;
    }

    // sender가 이 안에서 연결을 빼면 target이 사라진다.
    const Sending sending(*this);
    const NetValueContext context = WithReferences(given, *largeWriter_);
    target->traffic.BeginNotes(sender.WantsNotes());
    const NetMessageRoom room = sender.MessageRoom();
    if (room.largest == 0) {
        return 0; // 닫는 중이다
    }

    PendingObjects& pending = target->pending[static_cast<usize>(Phase::Large)];
    if (target->waitingBytes != 0) {
        const uint32 waiting = target->waitingIndex;
        const uint64 bits = pending.bits[waiting / WordBits];
        // 메시지의 상한이 그 크기보다 줄었으면 자리가 나도 보낼 수 없다. 다시 써서 가린다.
        if (((bits >> (waiting % WordBits)) & 1) != 0 && target->waitingBytes <= room.largest &&
            !HasRoom(*target, room, target->waitingBytes)) {
            if (context.stats != nullptr) {
                context.stats->Add(StatReplLargeWaiting);
            }

            return 0;
        }

        target->waitingBytes = 0;
    }

    if (pending.count == 0) {
        return 0; // 거의 언제나 그렇다
    }

    usize sent = 0;
    const auto count = static_cast<uint32>(slots_.Size());
    // 멈춘 곳에서 이어 한 바퀴 돈다.
    for (uint32 step = 0; step < count; ++step) {
        const uint32 index = pending.cursor < count ? pending.cursor : 0;
        const uint64 rest = pending.bits[index / WordBits] >> (index % WordBits);
        if ((rest & 1) == 0) {
            // 빈 word는 통째로 건너뛴다. 끝을 넘겨 세면 앞쪽을 보기 전에 한 바퀴가 끝난다.
            const uint32 whole = WordBits - index % WordBits;
            const uint32 empty = whole < count - index ? whole : count - index;
            const uint32 skipped = rest != 0 ? 1 : empty;
            pending.cursor = index + skipped;
            step += skipped - 1;
            continue;
        }

        const WriteOutcome outcome = WriteMessage(*target, index, sender, context);
        // 보내지 못한 레코드의 필드가 다음 레코드의 것으로 세이지 않게 한다.
        target->traffic.DropFields(0);
        largeWriter_->calls.Clear();
        if (outcome == WriteOutcome::Full) {
            break;
        }

        sent += outcome == WriteOutcome::Written ? 1 : 0;
        pending.cursor = index + 1;
    }

    TakeCounts(*largeWriter_);
    TakeNotes(*target);
    return sent;
}

bool NetServerReplication::HasRoom(const Connection& connection, const NetMessageRoom& room,
                                   usize bytes) noexcept {
    return bytes <= room.now && (connection.messages.IsEmpty() ||
                                 connection.messageBytes + bytes <= NetMaxReliableMessageBytes);
}

// 지금은 보낼 수 없으면 Full이다.
NetServerReplication::WriteOutcome
NetServerReplication::WriteMessage(Connection& connection, uint32 index, NetMessageSender& sender,
                                   const NetValueContext& context) noexcept {
    NetStateWriter& writer = *largeWriter_;
    const uint32 number = connection.number;
    if (!message_.TryResize(NetMaxReliableMessageBytes) ||
        !connection.messages.TryEnsureCapacity(connection.messages.Size() + 1)) {
        CountDeferred(context);
        return WriteOutcome::Full;
    }

    Record& record = RecordOf(connection, index);
    // 상한까지만 쓴다. RPC가 레코드를 상한 밖으로 밀어내지 않는다.
    const NetMessageRoom room = sender.MessageRoom();
    const usize limit = room.largest < message_.Size() ? room.largest : message_.Size();
    NetBitWriter bits(Span<uint8>(message_.Data(), limit));
    bits.WriteBits(NetLargeRecordMessageKind, NetBitsPerByte);
    WriteStateHeader(bits, NetStateHeader{.worldEpoch = worldEpoch_,
                                          .revision = revision_,
                                          .serverTick = serverTick_,
                                          .indexBits = indexBits_});
    // 메시지는 잃지 않으므로 확정된 곳에서 이어 싣는다. 그러면 앞의 갱신을 잃어도 다시 보낼 것이
    // 없다.
    writer.tokens.BeginFrame(connection.knownTokens);
    writer.tokens.BeginRecord(NetMaxTokens);
    Record based = record;
    based.sent = record.acked;
    based.rpcs = false; // RPC만 남았으면 패킷으로 간다
    RpcSpace rpcs{.items = NoLimit, .wanted = record.rpcs};
    const usize start = bits.BitPosition();
    const WriteOutcome outcome = WriteRecord(writer, connection, based, index, bits, rpcs, context);
    const usize end = bits.BitPosition();
    bits.AlignToByte();
    if (outcome == WriteOutcome::Nothing) {
        SettleNothing(connection, index);
        return outcome;
    }

    if (outcome == WriteOutcome::NotReady) {
        return outcome;
    }

    const usize bytes = bits.View().Size();
    const bool fits = outcome == WriteOutcome::Written && bytes <= room.largest;
    if (fits && !HasRoom(connection, room, bytes)) {
        connection.waitingIndex = index;
        connection.waitingBytes = bytes;
        if (context.stats != nullptr) {
            context.stats->Add(StatReplLargeWaiting);
        }

        return WriteOutcome::Full;
    }

    // 보낸 뒤에는 실패할 수 없으므로 정의한 번호를 먼저 옮겨 적는다.
    LargeRecord message(NetAllocator());
    if (fits && (!message.tokens.TryAppend(writer.tokens.RecordDefinitions()) ||
                 !rpcs_->TryListWritten(number, writer.calls.View(), message.rpcs))) {
        CountDeferred(context);
        return WriteOutcome::Full;
    }

    NetMessageOptions options;
    if (fits && sender.WantsNotes()) {
        // 조각마다 붙는 것은 레코드까지다. 안의 것은 첫 조각에만 붙는다.
        const Written written{.index = index,
                              .start = static_cast<uint32>(start),
                              .bits = static_cast<uint32>(end - start),
                              .fieldsEnd = connection.traffic.FieldCount(),
                              .callsEnd = writer.calls.Size()};
        writer.notes.Clear();
        NetStateNoteWriter notes(writer.notes);
        notes.AddRecord(NoteOf(connection, written, 0));
        const usize recordBytes = writer.notes.Size();
        NoteContents(writer, connection, written, 0, {}, notes);
        options.isNoteCut = notes.HasFailed() || connection.traffic.IsNoteLost();
        if (!options.isNoteCut) {
            options.note = writer.notes.View().Slice(0, recordBytes);
            options.firstNote =
                writer.notes.View().Slice(recordBytes, writer.notes.Size() - recordBytes);
        }
    }

    auto sequence = fits ? sender.TrySendMessage(bits.View(), options)
                         : Result<uint32>::Failure(ErrorCode::InvalidArgument);
    if (!sequence && sequence.Error() != ErrorCode::InvalidArgument) {
        CountDeferred(context);
        return WriteOutcome::Full;
    }

    const NetSchema& schema = table_->At(slots_[index].parts[0].schema)->Schema();
    if (!sequence) {
        // 메시지로도 보낼 수 없는 크기다. 다음에 바뀔 때 다시 해 본다.
        if (!record.blocked) {
            Log::Error(LogNetRepl,
                       "Object {Index} of {Type} does not fit in one message and was not sent to "
                       "connection {Connection}",
                       index, schema.Name(), LogNumberOf(number));
        }

        SetBlocked(connection, index);
        SetPending(connection, index, false);
        if (context.stats != nullptr) {
            context.stats->Add(StatReplOversize);
        }

        if (slots_[index].state == SlotState::Stopping) {
            // 더 바뀌지 않으므로 기다려도 가지 않는다. 마지막 값 없이 끊는다.
            BeginDestroy(connection, index,
                         static_cast<uint8>(record.state == NetRecordState::Creating
                                                ? NetRecordEnd::Destroyed
                                                : NetRecordEnd::Detached));
        }

        return WriteOutcome::NotReady;
    }

    message.sequence = sequence.Value();
    message.bytes = bytes;
    message.item =
        NetPacketItem{.kind = static_cast<uint32>(record.state == NetRecordState::Creating
                                                      ? NetRecordKind::Create
                                                      : NetRecordKind::Update),
                      .id = (index | uint32{record.epoch} << NetObjectId::IndexBits),
                      .first = record.acked,
                      .second = revision_};
    (void)connection.messages.TryPushBack(Move(message));
    connection.messageBytes += bytes;
    if (traffic_[slots_[index].parts[0].schema].large++ == 0) {
        Log::Warning(
            LogNetRepl,
            "A record of {Type} takes {Bytes} bytes, more than one packet. It is sent as a "
            "reliable message",
            schema.Name(), bytes);
    }

    record.messageInFlight = true;
    rpcs_->CommitWritten(number, writer.calls, {.rpcs = &writer.sentCalls, .stats = context.stats});
    CommitRecord(writer, connection,
                 {.index = index,
                  .bits = static_cast<uint32>(bytes * NetBitsPerByte),
                  .fieldsEnd = connection.traffic.FieldCount(),
                  .delta = writer.delta},
                 context);
    if (context.stats != nullptr) {
        context.stats->Add(StatReplLargeRecords);
        context.stats->Add(StatReplTokenBytes, writer.tokens.DefinitionBits() / NetBitsPerByte);
    }

    return WriteOutcome::Written;
}

void NetServerReplication::OnMessageDelivered(uint32 connection, uint32 sequence) noexcept {
    RequireNotSending();
    Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return;
    }

    if (rpcs_->OnMessageDelivered(connection, sequence)) {
        return;
    }

    if (target->messages.IsEmpty() || target->messages[0].sequence != sequence) {
        levels_->OnMessageDelivered(connection, sequence);
        return;
    }

    const LargeRecord message = Move(target->messages[0]);
    (void)target->messages.TryRemoveAt(0);
    target->messageBytes -= message.bytes;
    RecordOf(*target, message.item.id & NetObjectId::MaxIndex).messageInFlight = false;
    for (const uint32 token : message.tokens) {
        NetTokenWriter::MarkKnown(target->knownTokens, token);
    }

    for (const NetPacketItem& item : message.rpcs) {
        rpcs_->OnItem(connection, item, true);
    }

    ResolveItem(*target, message.item, true);
}

void NetServerReplication::OnPacketFate(uint32 connection, const NetPacketFate& fate) noexcept {
    RequireNotSending();
    Connection* target = ConnectionOf(connection);
    if (target == nullptr || fate.number < target->firstPacket) {
        return;
    }

    // 레코드의 결말이 보낼 것을 다시 정하므로 RPC가 먼저다.
    for (const NetPacketItem& item : fate.items) {
        if (item.kind == NetRpcItemKind) {
            rpcs_->OnItem(connection, item, fate.delivered);
        }
    }

    for (const NetPacketItem& item : fate.items) {
        if (item.kind == NetTokenItemKind) {
            // 잃은 정의는 다음에 쓸 때 다시 싣는다.
            if (fate.delivered) {
                NetTokenWriter::MarkKnown(target->knownTokens, item.id);
            }

            continue;
        }

        const auto kind = static_cast<NetRecordKind>(item.kind);
        // 다른 계층의 것일 수 있다.
        if (kind == NetRecordKind::Create || kind == NetRecordKind::Update ||
            kind == NetRecordKind::Destroy) {
            ResolveItem(*target, item, fate.delivered);
        }
    }
}

void NetServerReplication::ResolveItem(Connection& connection, const NetPacketItem& item,
                                       bool delivered) noexcept {
    const uint32 index = item.id & NetObjectId::MaxIndex;
    if (index >= slots_.Size()) {
        return;
    }

    if (FindRecord(connection, index)->outstanding == 0) {
        return; // 이 번호를 전에 쓰던 연결의 것이다
    }

    Record& record = RecordOf(connection, index);

    bool isLosing = !delivered;
    --record.outstanding;
    --connection.outstanding;
    record.rpcsStalled = false;
    const bool current = !record.held && item.id >> NetObjectId::IndexBits == record.epoch;
    if (record.outstanding == 0) {
        record.epochsUsed = 0;
        record.held = false;
    }

    if (current) {
        --record.inFlight;
        if (!delivered) {
            record.sent = record.acked;
            if (!slots_[index].parts.IsEmpty()) {
                ++traffic_[slots_[index].parts[0].schema].resent;
            }
        } else if (static_cast<NetRecordKind>(item.kind) == NetRecordKind::Destroy) {
            rpcs_->ConfirmSealed(connection.number, index);
            Forget(connection, index);
            return;
        } else {
            SetState(connection, index, NetRecordState::Present);
            if (item.first <= record.acked && item.second > record.acked) {
                record.acked = item.second;
                // 앞의 손실로 되돌린 곳을 뒤의 레코드가 이미 채웠을 수 있다.
                record.sent = record.sent < record.acked ? record.acked : record.sent;
                EndInitial(connection, record);
            }
        }

        // 뒤 구간의 확정이 먼저 와서 버려졌으면 그 구간을 다시 보낸다.
        if (record.inFlight == 0 && record.acked < record.sent) {
            record.sent = record.acked;
            isLosing = true;
        }
    }

    ResetIfIdle(connection, index);
    Refresh(connection, index, isLosing);
}

} // namespace rocks::net
